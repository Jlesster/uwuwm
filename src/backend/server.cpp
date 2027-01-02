#include "backend/server.hpp"

#include "backend/output.hpp"
#include "config/config.hpp"
#include "config/watcher.hpp"
#include "core/spawn.hpp"
#include "input/cursor.hpp"
#include "input/seat.hpp"
#include "lua/runtime.hpp"
#include "scenefx/render/fx_renderer/fx_renderer.h"
#include "shell/client.hpp"
#include "wayland/wayland_headers.hpp"
#include "wlr-output-power-management-unstable-v1-protocol.h"
#include "wlr/backend/session.h"
#include "wlr/types/wlr_gamma_control_v1.h"
#include "wlr/types/wlr_output_power_management_v1.h"
#include "wlr/xcursor.h"

#include <wayland-server-core.h>
#include <wayland-server-protocol.h>
#include <wayland-util.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <spawn.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon.h>
#include <csignal>
#include <cstddef>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>

namespace uwuwm {
namespace {
static_assert(config::kShift == static_cast<uint32_t>(WLR_MODIFIER_SHIFT) &&
              config::kCtrl == static_cast<uint32_t>(WLR_MODIFIER_CTRL) &&
              config::kAlt == static_cast<uint32_t>(WLR_MODIFIER_ALT) &&
              config::kSuper == static_cast<uint32_t>(WLR_MODIFIER_LOGO));

static wlr_output_mode* find_mode(wlr_output* out,
                                  const config::OutputRule::Mode& want) {
	wlr_output_mode* best = nullptr;
	wlr_output_mode* m;
	const int want_mhz = want.refresh * 1000;
	wl_list_for_each(m, &out->modes, link) {
		if(m->width != want.width || m->height != want.height) continue;
		if(!best) {
			best = m;
		} else if(want.refresh == 0) {
			if(m->refresh > best->refresh) best = m;
		} else if(std::abs(m->refresh - want_mhz) <
		          std::abs(best->refresh - want_mhz)) {
			best = m;
		}
	}
	return best;
}

static int render_delay(const Output& out) {
	if(out.max_render_time <= 0 || out.refresh_ns <= 0 ||
	   out.output->adaptive_sync_status == WLR_OUTPUT_ADAPTIVE_SYNC_ENABLED)
		return 0;
	timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	const int64_t since =
	    (now.tv_sec - out.last_present.tv_sec) * 1'000'000'000LL +
	    (now.tv_nsec - out.last_present.tv_nsec);
	if(since < 0) return 0;
	const int64_t left = out.refresh_ns - since % out.refresh_ns;
	return static_cast<int>(left / 1'000'000) - out.max_render_time;
}

};  // namespace

static void launch(std::vector<const char*> argv) {
	argv.push_back(nullptr);
	sigset_t def;
	sigemptyset(&def);
	sigaddset(&def, SIGCHLD);
	sigaddset(&def, SIGPIPE);
	posix_spawnattr_t attr;
	posix_spawnattr_init(&attr);
	posix_spawnattr_setsigdefault(&attr, &def);
	posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGDEF);
	pid_t pid;
	posix_spawnp(&pid,
	             argv[0],
	             nullptr,
	             &attr,
	             const_cast<char**>(argv.data()),
	             environ);
	posix_spawnattr_destroy(&attr);
}

void spawn(const std::string& cmd) {
	if(!cmd.empty()) launch({"sh", "-c", cmd.c_str()});
}

void notify(const std::string& title,
            const std::string& body,
            bool critical,
            unsigned delay) {
	std::string safe;
	for(char c : body) {
		if(c == '&')
			safe += "&amp;";
		else if(c == '<')
			safe += "&lt;";
		else if(c == '>')
			safe += "&gt;";
		else
			safe += c;
	}
	const std::string wait = std::to_string(delay);
	launch({"sh",
	        "-c",
	        "sleep \"$0\"; exec notify-send -a uwuwm -i uwuwm -u \"$@\"",
	        wait.c_str(),
	        critical ? "critical" : "normal",
	        "--",
	        title.c_str(),
	        safe.c_str()});
}

UwUCore::~UwUCore() {
	cleanup();
}

bool UwUCore::init() {
	struct sigaction sa{};
	sa.sa_handler = SIG_DFL;
	sa.sa_flags = SA_NOCLDWAIT;
	sigaction(SIGCHLD, &sa, nullptr);
	signal(SIGPIPE, SIG_IGN);
	runtime_ = lua::Runtime::load(lua::config_path(), config_error_);
	config_ = runtime_ ? runtime_->config : config::Config::defaults();

	display_ = wl_display_create();
	if(!display_) {
		std::cerr << "[ERROR] Failed to create display" << std::endl;
		return false;
	}

	event_loop_ = wl_display_get_event_loop(display_);
	event_timer_ = wl_event_loop_add_timer(event_loop_, flush_events, this);

	backend_ = wlr_backend_autocreate(event_loop_, &session_);
	if(!backend_) {
		std::cerr << "[ERROR] Failed to create backend" << std::endl;
		return false;
	}

	renderer_ = fx_renderer_create(backend_);
	if(!renderer_) {
		std::cerr << "[ERROR] Failed to create renderer" << std::endl;
		return false;
	}

	if(!wlr_renderer_init_wl_shm(renderer_, display_)) {
		std::cerr << "[ERROR] Fauled to init shm" << std::endl;
		return false;
	}
	wlr_linux_dmabuf_v1* dmabuf = nullptr;
	if(wlr_renderer_get_texture_formats(renderer_, WLR_BUFFER_CAP_DMABUF))
		dmabuf =
		    wlr_linux_dmabuf_v1_create_with_renderer(display_, 4, renderer_);

	allocator_ = wlr_allocator_autocreate(backend_, renderer_);
	if(!allocator_) {
		std::cerr << "[ERROR] Failed to create allocator" << std::endl;
		return false;
	}

	compositor_ = wlr_compositor_create(display_, 6, renderer_);
	if(!compositor_) {
		std::cerr << "[ERROR] Failed to create compositor" << std::endl;
		return false;
	}

	const int drm_fd = wlr_renderer_get_drm_fd(renderer_);
	if(drm_fd >= 0 && renderer_->features.timeline &&
	   backend_->features.timeline) {
		wlr_linux_drm_syncobj_manager_v1_create(display_, 1, drm_fd);
		std::cerr << "[INFO] explicit sync enabled" << std::endl;
	}

	wlr_subcompositor_create(display_);
	wlr_data_device_manager_create(display_);
	wlr_primary_selection_v1_device_manager_create(display_);
	wlr_viewporter_create(display_);
	wlr_fractional_scale_manager_v1_create(display_, 1);
	wlr_single_pixel_buffer_manager_v1_create(display_);
	wlr_data_control_manager_v1_create(display_);
	wlr_ext_data_control_manager_v1_create(display_, 1);

	scene_ = wlr_scene_create();
	if(!scene_) {
		std::cerr << "[ERROR] failed to create scene" << std::endl;
		return false;
	}

	if(dmabuf) wlr_scene_set_linux_dmabuf_v1(scene_, dmabuf);
	wlr_presentation_create(display_, backend_, 2);

	auto* gamma = wlr_gamma_control_manager_v1_create(display_);
	if(!gamma) {
		std::cerr << "[ERROR] failed to create gamma control manager"
		          << std::endl;
		return false;
	}

	auto* power = wlr_output_power_manager_v1_create(display_);
	if(!power) {
		std::cerr << "[ERROR] failed to create power manager" << std::endl;
		return false;
	}

	output_layout_ = wlr_output_layout_create(display_);
	if(!output_layout_) {
		std::cerr << "[ERROR] failed to create output layout" << std::endl;
		return false;
	}

	wlr_scene_set_gamma_control_manager_v1(scene_, gamma);
	wlr_xdg_output_manager_v1_create(display_, output_layout_);
	wlr_screencopy_manager_v1_create(display_);

	auto* reg = wlr_xdg_foreign_registry_create(display_);
	wlr_xdg_foreign_v1_create(display_, reg);
	wlr_xdg_foreign_v2_create(display_, reg);

	wlr_ext_image_copy_capture_manager_v1_create(display_, 1);
	wlr_ext_output_image_capture_source_manager_v1_create(display_, 1);

	init_capture();

	scene_layout_ = wlr_scene_attach_output_layout(scene_, output_layout_);

	new_output_.connect(
	    &backend_->events.new_output, this, &UwUCore::handle_new_output);
	output_power_.connect(
	    &power->events.set_mode, this, &UwUCore::handle_set_power_mode);

	seat_ = input::Seat::create(display_, backend_, output_layout_);
	if(!seat_) {
		std::cerr << "[ERROR] Failed to create seat" << std::endl;
		return false;
	}

	tearing_ = wlr_tearing_control_manager_v1_create(display_, 1);
	idle_notifier_ = wlr_idle_notifier_v1_create(display_);
	seat_->set_idle_notifier(idle_notifier_);
	auto* inhibit = wlr_idle_inhibit_v1_create(display_);
	new_inhibitor_.connect(
	    &inhibit->events.new_inhibitor, this, &UwUCore::handle_new_inhibitor);

	seat_->set_mousebind_handler(
	    [this](uint32_t mods, uint32_t button, shell::Client* c) {
		    mods &= config::kModMask;
		    const config::Action* a = config_.binds.find_mouse(mods, button);
		    if(!a || (lock_->locked() && !a->locked)) return false;
		    return actions_.run(*a, Ctx{c, true});
	    });
	seat_->set_bind_probe([this](uint32_t mods, uint32_t code) {
		const auto* a = config_.binds.find_mouse(mods & config::kModMask, code);
		return a && (!lock_->locked() || a->locked);
	});
	seat_->set_keybind_handler([this](uint32_t mods, xkb_keysym_t sym) {
		return handle_keybind(mods, sym);
	});

	auto* content = wlr_scene_tree_create(&scene_->tree);
	shell_ = shell::Shell::create(display_, content, config_);
	if(!shell_) {
		std::cerr << "[ERROR] Failed to create shell" << std::endl;
		return false;
	}

	seat_->set_drag_tree(wlr_scene_tree_create(&scene_->tree));

	lock_ = std::make_unique<SessionLock>(
	    display_, scene_, output_layout_, seat_.get());

	seat_->set_hit_test([this](double x, double y) {
		return lock_->locked() ? lock_->hit_test(x, y) : shell_->hit_test(x, y);
	});

	shell_->set_seat(seat_.get());
	shell_->hooks.unmap = [this](shell::Client* c) {
		remove_toplevel(c);
		queue_window_event(lua::Event::Type::WindowClose, c);
		seat_->cursor()->release(c);
		if(seat_->focused() == c) seat_->refocus(c);
	};
	shell_->hooks.default_output = [this]() -> wlr_output* {
		for(auto& o : outputs_)
			if(o->scene_output) return o->output;
		return nullptr;
	};
	shell_->hooks.output_box = [this](wlr_output* o) {
		wlr_box box{};
		wlr_output_layout_get_box(output_layout_, o, &box);
		return box;
	};
	shell_->hooks.layer_focus = [this](wlr_layer_surface_v1* l) {
		seat_->focus_layer(l);
	};
	shell_->hooks.layer_blur = [this](wlr_layer_surface_v1* l) {
		seat_->blur_layer(l);
	};
	shell_->hooks.activate = [this](shell::Client* c) {
		if(lock_->locked()) return;
		shell_->reveal(c);
		seat_->focus(c);
	};
	shell_->hooks.active_workspace = [this](shell::Monitor& m, size_t idx) {
		if(lock_->locked()) return;
		shell_->show_workspace(m, idx);
		seat_->refocus();
	};
	shell_->hooks.opened = [this](shell::Client* c) {
		add_toplevel(c);
		queue_window_event(lua::Event::Type::WindowOpen, c);
	};
	shell_->hooks.workspace_changed = [this](shell::Monitor& m,
	                                         size_t previous) {
		queue_event({.type = lua::Event::Type::Workspace,
		             .workspace = m.current,
		             .previous = previous,
		             .monitor = m.output->name});
	};
	shell_->hooks.retitled = [this](shell::Client* c) {
		update_toplevel(c);
		const bool was_focused = c == seat_->focused();
		shell_->apply_late_rules(c);
		if(was_focused && !c->visible()) seat_->refocus(c);
	};

	// focus event for lua
	seat_->set_focus_listener([this](shell::Client* c) {
		queue_window_event(lua::Event::Type::WindowFocus, c);
	});

	// put hooks before this pls n thx future me
	seat_->set_shell(shell_.get());

	SOCKET_NAME = wl_display_add_socket_auto(display_);
	if(!SOCKET_NAME) {
		std::cerr << "[ERROR] Failed to create socket" << std::endl;
		return false;
	}

	xwayland_ = wlr_xwayland_create(display_, compositor_, true);
	if(xwayland_) {
		xwayland_ready_.connect(
		    &xwayland_->events.ready, this, &UwUCore::handle_xwayland_ready);
		new_xwayland_surface_.connect(
		    &xwayland_->events.new_surface, [this](void* d) {
			    shell_->add_xwayland(static_cast<wlr_xwayland_surface*>(d));
		    });
	} else {
		std::cerr << "[WARN] no xwayland" << std::endl;
	}

	register_actions();

	set_lua_host();
	apply_config();

	watcher_ = config::Watcher::create(
	    event_loop_, lua::config_path(), [this] { reload_config(); });

	return true;
}

void UwUCore::set_lua_host() {
	if(!runtime_) return;
	runtime_->set_host({
	    .run = [this](const config::Action& a,
		              shell::Client* c) { actions_.run(a, Ctx{c}); },
	    .focused = [this] { return seat_->focused(); },
	    .find = [this](uint64_t id) { return shell_->find_client(id); },
	    .clients = [this] { return shell_->clients(); },
	    .workspace = [this]() -> size_t {
		    auto* m = shell_->active_monitor();
		    return m ? m->current : 0;
	    },
	});
}

void UwUCore::reload_config() {
	std::string error;
	auto next = lua::Runtime::load(lua::config_path(), error);
	if(!next) {
		if(!error.empty())
			notify("uwuwm: config error, keeping the old one", error, true);
		return;
	}

	next->config.workspaces = config_.workspaces;

	runtime_ = std::move(next);
	set_lua_host();
	config_ = runtime_->config;
	apply_config();

	// services started by the init system or dbus don't inherit our environment
	if(session_started_ && !config_.cursor_theme.empty())
		spawn("uwuwm-session env XCURSOR_THEME XCURSOR_SIZE");

	queue_event({.type = lua::Event::Type::Reload});
	notify("uwuwm", "config reloaded");
}

std::string fuzzel_color(const float (&c)[4]) {
	const float a = c[3];
	auto byte = [](float v) {
		return std::clamp(static_cast<int>(std::lround(v * 255.0f)), 0, 255);
	};
	auto rgb = [&](float v) { return byte(a > 0.0f ? v / a : 0.0f); };
	return std::format(
	    "{:02x}{:02x}{:02x}{:02x}", rgb(c[0]), rgb(c[1]), rgb(c[2]), byte(a));
}

void UwUCore::write_picker_theme() {
	std::error_code ec;
	const char* xdg = std::getenv("XDG_RUNTIME_DIR");
	if(!xdg || !*xdg) {
		std::cerr << "[WARN] $XDG_RUNTIME_DIR is not set";
		return;
	}

	const auto dir = std::filesystem::path(xdg) / "uwuwm";
	std::filesystem::create_directories(dir, ec);
	if(ec) {
		std::cerr << "[WARN] Failed to create $XDG_RUNTIME_DIR/uwuwm"
		          << std::endl;
		return;
	}

	std::ofstream out(dir / "fuzzel.ini");
	const auto accent = fuzzel_color(config_.border_focused);

	out << "[main]\n"
	    << "font=Maple Mono FN CN:size=14\n"
	    << "horizontal-pad=16\n"
	    << "vertical-pad=12\n"
	    << "inner-pad=8\n\n"
	    << "[colors]\n"
	    << "background=1e1e2eff\n"
	    << "text=cdd6f4ff\n"
	    << "input=cdd6f4ff\n"
	    << "selection=313244ff\n"
	    << "selection-text=cdd6f4ff\n"
	    << "prompt=" << accent << "\n"
	    << "match=" << accent << "\n"
	    << "selection-match=" << accent << "\n"
	    << "border=" << accent << "\n\n"
	    << "[border]\n"
	    << "width=" << config_.border_width << "\n"
	    << "radius=" << config_.rounding[0] << "\n";

	if(!out) std::cerr << "[WARN] Failed to write fuzzel.ini" << std::endl;
}

void UwUCore::queue_event(lua::Event ev) {
	if(!event_timer_ || !runtime_ || !runtime_->wants(ev.type)) return;
	if(events_.empty()) wl_event_source_timer_update(event_timer_, 1);
	events_.push_back(std::move(ev));
}

void UwUCore::queue_window_event(lua::Event::Type type, shell::Client* c) {
	lua::Event ev{.type = type};
	if(c) ev.window = lua::snapshot(*c, c == seat_->focused());
	queue_event(std::move(ev));
}

int UwUCore::flush_events(void* data) {
	auto* self = static_cast<UwUCore*>(data);
	const auto batch = std::exchange(self->events_, {});
	for(const auto& ev : batch)
		if(self->runtime_) self->runtime_->emit(ev);
	return 0;
}

void UwUCore::run() {
	if(!wlr_backend_start(backend_)) {
		std::cerr << "[ERROR] Failed to start backend" << std::endl;
		return;
	}
	setenv("WAYLAND_DISPLAY", SOCKET_NAME, 1);
	if(xwayland_) setenv("DISPLAY", xwayland_->display_name, 1);
	setenv("XDG_CURRENT_DESKTOP", "UwUwm", 1);
	setenv("XDG_SESSION_TYPE", "wayland", 1);
	setenv("XDG_SESSION_DESKTOP", "UwUwm", 1);

	if(std::getenv("DBUS_SESSION_BUS_ADDRESS") == nullptr) {
		const auto* runtime_dir = std::getenv("XDG_RUNTIME_DIR");
		if(runtime_dir) {
			const auto address =
			    std::string("unix:path=") + runtime_dir + "/bus";
			setenv("DBUS_SESSION_BUS_ADDRESS", address.c_str(), 1);
		}
	}

	if(session_) {
		std::string cmd =
		    "uwuwm-session start "
		    "WAYLAND_DISPLAY DISPLAY XDG_CURRENT_DESKTOP XDG_SESSION_TYPE "
		    "XDG_SESSION_DESKTOP GTK_CSD XCURSOR_THEME XCURSOR_SIZE ";
		for(const auto& entry : config_.env)
			cmd += entry.first + " ";
		spawn(cmd);
		session_started_ = true;
	}

	for(const auto& cmd : config_.autostart)
		spawn(cmd);

	queue_event({.type = lua::Event::Type::Startup});

	if(!config_error_.empty())
		notify("uwuwm: config error, using defaults", config_error_, true, 3);

	wl_display_run(display_);
}

void UwUCore::cleanup() {
	if(session_started_) spawn("uwuwm-session stop");
	watcher_.reset();

	if(xwayland_) {
		xwayland_ready_.disconnect();
		new_xwayland_surface_.disconnect();
		wlr_xwayland_destroy(xwayland_);
		xwayland_ = nullptr;
	}

	if(event_timer_) wl_event_source_remove(event_timer_);
	event_timer_ = nullptr;

	if(display_) wl_display_destroy_clients(display_);
	outputs_.clear();

	if(capture_kick_) wl_event_source_remove(capture_kick_);
	capture_kick_ = nullptr;

	new_output_.disconnect();
	new_inhibitor_.disconnect();
	output_power_.disconnect();
	capture_request_.disconnect();

	lock_.reset();
	shell_.reset();
	seat_.reset();

	if(scene_) wlr_scene_node_destroy(&scene_->tree.node);
	if(output_layout_) wlr_output_layout_destroy(output_layout_);
	if(backend_) wlr_backend_destroy(backend_);
	if(display_) wl_display_destroy(display_);
}

void UwUCore::handle_new_output(wlr_output* wlr_out) {
	if(!wlr_output_init_render(wlr_out, allocator_, renderer_)) {
		std::cerr << "[ERROR] failed to init render for output" << std::endl;
		return;
	}

	auto out = std::make_unique<Output>(this, wlr_out);
	out->render_timer =
	    wl_event_loop_add_timer(event_loop_, handle_render_timer, out.get());
	auto* o = out.get();
	out->frame.connect(&wlr_out->events.frame,
	                   [this, o](void*) { handle_frame(*o); });
	out->present.connect(&wlr_out->events.present, [o](void* d) {
		auto* ev = static_cast<wlr_output_event_present*>(d);
		if(!ev->presented) return;
		o->last_present = ev->when;
		o->refresh_ns = ev->refresh;
	});
	out->request_state.connect(&wlr_out->events.request_state, [this](void* d) {
		auto* ev = static_cast<wlr_output_event_request_state*>(d);
		wlr_output_commit_state(ev->output, ev->state);
		update_area();
	});
	out->destroy.connect(&wlr_out->events.destroy,
	                     [this, o](void*) { handle_destroy(*o); });

	Output& ref = *out;
	outputs_.push_back(std::move(out));
	apply_output(ref);
	update_area();
}

void UwUCore::apply_output(Output& out) {
	wlr_output* wlr_out = out.output;
	const config::OutputRule* found = config_.output_rule(wlr_out->name);
	const config::OutputRule rule = found ? *found : config::OutputRule{};
	out.max_render_time = rule.max_render_time;
	out.allow_tearing = rule.allow_tearing;

	wlr_output_state state;
	wlr_output_state_init(&state);
	wlr_output_state_set_enabled(&state, rule.enabled);

	if(!rule.enabled) {
		if(out.scene_output) {
			// removing from the layout also destroys the scene output
			wlr_output_layout_remove(output_layout_, wlr_out);
			out.scene_output = nullptr;
			shell_->remove_monitor(wlr_out);
		}
		wlr_output_commit_state(wlr_out, &state);
		wlr_output_state_finish(&state);
		return;
	}

	wlr_output_mode* preferred = wlr_output_preferred_mode(wlr_out);
	wlr_output_mode* mode =
	    rule.mode ? find_mode(wlr_out, *rule.mode) : preferred;

	if(mode)
		wlr_output_state_set_mode(&state, mode);
	else if(rule.mode)
		wlr_output_state_set_custom_mode(&state,
		                                 rule.mode->width,
		                                 rule.mode->height,
		                                 rule.mode->refresh * 1000);

	if(wlr_out->adaptive_sync_supported)
		wlr_output_state_set_adaptive_sync_enabled(&state, rule.adaptive_sync);

	wlr_output_state_set_scale(&state, rule.scale);
	wlr_output_state_set_transform(&state, rule.transform);

	if(!wlr_output_test_state(wlr_out, &state)) {
		std::cerr << "[WARN] bad output rule for " << wlr_out->name
		          << ", using defaults" << std::endl;
		wlr_output_state_finish(&state);
		wlr_output_state_init(&state);
		wlr_output_state_set_enabled(&state, true);
		if(preferred) wlr_output_state_set_mode(&state, preferred);
	}

	if(!wlr_output_commit_state(wlr_out, &state))
		std::cerr << "[ERROR] failed to commit " << wlr_out->name << std::endl;
	wlr_output_state_finish(&state);

	const bool fresh = !out.scene_output;
	if(fresh) out.scene_output = wlr_scene_output_create(scene_, wlr_out);

	auto* l_output =
	    rule.position
	        ? wlr_output_layout_add(
	              output_layout_, wlr_out, rule.position->x, rule.position->y)
	        : wlr_output_layout_add_auto(output_layout_, wlr_out);

	if(fresh) {
		wlr_scene_output_layout_add_output(
		    scene_layout_, l_output, out.scene_output);
		shell_->add_monitor(wlr_out);
	}
}

void UwUCore::update_area() {
	if(!shell_) return;
	for(auto& out : outputs_)
		shell_->arrange_layers(out->output);
	if(lock_) lock_->arrange();
}

bool UwUCore::wants_tearing(const Output& out) const {
	if(!out.allow_tearing || !tearing_ || lock_->locked()) return false;
	shell::Client* c = shell_->fullscreen_on(out.output);
	return c && wlr_tearing_control_manager_v1_surface_hint_from_surface(
	                tearing_, c->surface()) ==
	                WP_TEARING_CONTROL_V1_PRESENTATION_HINT_ASYNC;
}

void UwUCore::handle_frame(Output& out) {
	if(!out.scene_output) return;
	const int delay = wants_tearing(out) ? 0 : render_delay(out);
	if(delay < 1) return render(out);
	wl_event_source_timer_update(out.render_timer, delay);
}

int UwUCore::handle_render_timer(void* data) {
	render(*static_cast<Output*>(data));
	return 0;
}

void UwUCore::render(Output& out) {
	wl_event_source_timer_update(out.render_timer, 0);
	if(!out.scene_output) return;

	auto& shell = out.owner_->shell_;
	const bool busy = shell && shell->tick_animations();
	out.owner_->seat_->cursor()->flush_resize();

	static bool was_busy = false;
	if(was_busy && !busy) out.owner_->seat_->cursor()->refresh_pointer();
	was_busy = busy;

	if(wlr_scene_output_needs_frame(out.scene_output)) {
		wlr_output_state state;
		wlr_output_state_init(&state);
		if(wlr_scene_output_build_state(out.scene_output, &state, nullptr)) {
			if(out.owner_->wants_tearing(out)) {
				state.tearing_page_flip = true;
				if(!wlr_output_test_state(out.output, &state))
					state.tearing_page_flip = false;
			}
			wlr_output_commit_state(out.output, &state);
		}
		wlr_output_state_finish(&state);
	}

	timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);

	wlr_scene_output_send_frame_done(out.scene_output, &now);

	if(busy) wlr_output_schedule_frame(out.output);
}

void UwUCore::handle_destroy(Output& out) {
	const bool was_nested = wlr_output_is_wl(out.output);

	wlr_output_layout_remove(output_layout_, out.output);
	if(shell_) shell_->remove_monitor(out.output);

	std::erase_if(outputs_, [&out](const std::unique_ptr<Output>& o) {
		return o.get() == &out;
	});

	update_area();

	if(was_nested && outputs_.empty()) wl_display_terminate(display_);
}

void UwUCore::handle_new_inhibitor(wlr_idle_inhibitor_v1* wlr) {
	auto* destroy = new Listener;
	destroy->connect(&wlr->events.destroy, [this, destroy](void*) {
		wlr_idle_notifier_v1_set_inhibited(idle_notifier_, --inhibitors_ > 0);
		delete destroy;  // nothing may follow
	});
	++inhibitors_;
	wlr_idle_notifier_v1_set_inhibited(idle_notifier_, true);
}

void UwUCore::apply_config() {
	for(const auto& [name, old] : std::views::reverse(env_saved_)) {
		if(old)
			setenv(name.c_str(), old->c_str(), 1);
		else
			unsetenv(name.c_str());
	}
	env_saved_.clear();

	if(config_.client_decorations)
		unsetenv("GTK_CSD");
	else
		setenv("GTK_CSD", "0", 1);

	auto override_env = [this](const std::string& name,
	                           const std::string& value) {
		const char* old = std::getenv(name.c_str());
		env_saved_.emplace_back(
		    name, old ? std::optional<std::string>(old) : std::nullopt);
		setenv(name.c_str(), value.c_str(), 1);
	};

	for(const auto& [name, value] : config_.env)
		override_env(name, value);

	// after env so cursor wins
	if(!config_.cursor_theme.empty()) {
		override_env("XCURSOR_THEME", config_.cursor_theme);
		override_env("XCURSOR_SIZE", std::to_string(config_.cursor_size));
	}

	if(seat_) seat_->apply_config(config_);
	if(shell_) shell_->apply_config(config_);

	for(auto& out : outputs_)
		apply_output(*out);

	update_area();
	if(xwayland_) set_xwayland_cursor();
	write_picker_theme();
}

bool UwUCore::handle_keybind(uint32_t mods, xkb_keysym_t sym) {
	mods &= config::kModMask;

	if(mods == (config::kCtrl | config::kAlt) && sym >= XKB_KEY_F1 &&
	   sym <= XKB_KEY_F12) {
		if(session_) wlr_session_change_vt(session_, sym - XKB_KEY_F1 + 1);
		return true;
	}

	if(lock_->locked()) {
		const config::Action* a = config_.binds.find(mods, sym);
		if(!a || !a->locked) return false;
		seat_->bind_repeats = a->repeating;
		return actions_.run(*a, Ctx{});
	}

	const config::Action* a = config_.binds.find(mods, sym);
	if(!a) return false;
	seat_->bind_repeats = a->repeating;
	return actions_.run(*a, Ctx{seat_->focused()});
}

void UwUCore::focus_step(int dir) {
	auto* f = seat_->focused();
	auto* n = shell_->neighbor(f, dir);
	if(!n) return;
	if(f && f->fullscreen() && n->pad().empty())
		shell_->set_fullscreen(f, false);
	shell_->reveal(n);
	seat_->focus(n);
}

void UwUCore::register_actions() {
	using config::Action;

	actions_.add("quit", [this](const Action&, const Ctx&) {
		wl_display_terminate(display_);
	});
	actions_.add("close", [](const Action&, const Ctx& c) {
		if(c.target) c.target->close();
	});
	actions_.add("spawn", [](const Action& a, const Ctx&) { spawn(a.arg); });
	actions_.add("toggle_layout", [this](const Action&, const Ctx&) {
		shell_->toggle_layout();
	});
	actions_.add("fullscreen", [this](const Action& a, const Ctx& c) {
		if(!c.target) return;
		const bool on = a.arg.empty() ? !c.target->fullscreen() : a.arg == "on";
		shell_->set_fullscreen(c.target, on);
	});
	actions_.add("maximize", [this](const Action& a, const Ctx& c) {
		if(!c.target) return;
		const bool on = a.arg.empty()
		                    ? c.target->fullscreen() || !c.target->maximized()
		                    : a.arg == "on";
		shell_->set_maximized(c.target, on);
	});
	actions_.add("toggle_float", [this](const Action& a, const Ctx& c) {
		if(!c.target) return;
		const bool on = a.arg.empty() ? !c.target->floating() : a.arg == "on";
		shell_->set_floating(c.target, on);
	});
	actions_.add("focus", [this](const Action&, const Ctx& c) {
		if(!c.target) return;
		shell_->reveal(c.target);
		seat_->focus(c.target);
	});
	actions_.add("focus_next",
	             [this](const Action&, const Ctx&) { focus_step(1); });
	actions_.add("focus_prev",
	             [this](const Action&, const Ctx&) { focus_step(-1); });
	actions_.add("workspace", [this](const Action& a, const Ctx&) {
		if(a.n < 0) return;
		shell_->switch_workspace(static_cast<size_t>(a.n));
		seat_->refocus();
	});
	actions_.add("move_to_workspace", [this](const Action& a, const Ctx& c) {
		if(a.n < 0 || !c.target || c.target->locked()) return;
		const bool was_focused = c.target == seat_->focused();
		shell_->move_to_workspace(c.target, static_cast<size_t>(a.n), a.follow);
		if(a.follow) {
			seat_->focus(c.target);
			seat_->cursor()->refresh_pointer();
		} else if(was_focused)
			seat_->refocus(c.target);
	});
	actions_.add("move_in_dir", [this](const Action& a, const Ctx& c) {
		shell_->move_in_direction(c.target, a.arg);
	});
	actions_.add("move_window", [this](const Action&, const Ctx& c) {
		if(c.target) seat_->cursor()->begin_move(c.target);
	});
	actions_.add("resize_window", [this](const Action&, const Ctx& c) {
		if(c.target) seat_->cursor()->begin_resize(c.target);
	});
	actions_.add("lua", [this](const Action& a, const Ctx& c) {
		if(!runtime_) return;
		std::optional<shell::Client*> under;
		if(c.from_pointer) under = c.target;
		runtime_->call(a.n, under, a.follow);
	});
	actions_.add("toggle_split", [this](const Action&, const Ctx& c) {
		shell_->toggle_split(c.target);
	});
	actions_.add("ratio", [this](const Action& a, const Ctx& c) {
		shell_->adjust_ratio(c.target, a.n / 100.0f);
	});
	actions_.add("scratchpad_toggle", [this](const Action& a, const Ctx&) {
		if(auto* c = shell_->toggle_scratchpad(a.arg))
			seat_->focus(c);
		else
			seat_->refocus();
	});
	actions_.add("scratchpad_send", [this](const Action& a, const Ctx& c) {
		if(!c.target) return;
		const bool was_focused = c.target == seat_->focused();
		shell_->send_to_scratchpad(c.target, a.arg);
		if(was_focused && !c.target->visible()) seat_->refocus(c.target);
	});
	actions_.add("scratchpad_release", [this](const Action&, const Ctx& c) {
		shell_->release_from_scratchpad(c.target);
	});
}

void UwUCore::handle_set_power_mode(wlr_output_power_v1_set_mode_event* ev) {
	const bool on = ev->mode == ZWLR_OUTPUT_POWER_V1_MODE_ON;

	wlr_output_state state;
	wlr_output_state_init(&state);
	wlr_output_state_set_enabled(&state, on);
	if(!wlr_output_commit_state(ev->output, &state))
		std::cerr << "[ERROR] failed to set power on " << ev->output->name
		          << std::endl;
	else if(on)
		wlr_output_schedule_frame(ev->output);
	wlr_output_state_finish(&state);
}

void UwUCore::handle_xwayland_ready() {
	wlr_xwayland_set_seat(xwayland_, seat_->wlr());
	set_xwayland_cursor();
}

void UwUCore::set_xwayland_cursor() {
	wlr_xcursor_manager* mgr = wlr_xcursor_manager_create(
	    config_.cursor_theme.empty() ? nullptr : config_.cursor_theme.c_str(),
	    config_.cursor_size);
	if(!mgr) return;
	wlr_xcursor_manager_load(mgr, 1);
	if(wlr_xcursor* cur = wlr_xcursor_manager_get_xcursor(mgr, "default", 1)) {
		wlr_xcursor_image* img = cur->images[0];
		wlr_xwayland_set_cursor(xwayland_,
		                        wlr_xcursor_image_get_buffer(img),
		                        img->hotspot_x,
		                        img->hotspot_y);
	}
	wlr_xcursor_manager_destroy(mgr);
}

}  // namespace uwuwm
