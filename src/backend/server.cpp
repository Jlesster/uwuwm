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

#include <unistd.h>
#include <xkbcommon/xkbcommon.h>
#include <csignal>
#include <cstddef>
#include <ctime>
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

};	// namespace

void spawn(const std::string& cmd) {
	if(cmd.empty()) return;
	if(fork() == 0) {
		setsid();
		signal(SIGCHLD, SIG_DFL);
		signal(SIGPIPE, SIG_DFL);
		execl("/bin/sh", "sh", "-c", cmd.c_str(), nullptr);
		_exit(1);
	}
}

void notify(const std::string& title,
			const std::string& body,
			bool critical,
			unsigned delay) {
	std::string safe;
	for(char c : body) {
		if(c == '&') safe += "&amp;";
		else if(c == '<') safe += "&lt;";
		else if(c == '>') safe += "&gt;";
		else safe += c;
	}
	if(fork() == 0) {
		setsid();
		signal(SIGCHLD, SIG_DFL);
		signal(SIGPIPE, SIG_DFL);
		if(delay) sleep(delay);
		execlp("notify-send",
			   "notify-send",
			   "-a",
			   "uwuwm",
			   "-u",
			   critical ? "critical" : "normal",
			   "--",
			   title.c_str(),
			   safe.c_str(),
			   nullptr);
		_exit(1);
	}
}

UwUCore::~UwUCore() { cleanup(); }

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

	new_output_.connect(&backend_->events.new_output, handle_new_output);
	output_power_.connect(&power->events.set_mode, handle_set_power_mode);

	seat_ = input::Seat::create(display_, backend_, output_layout_);
	if(!seat_) {
		std::cerr << "[ERROR] Failed to create seat" << std::endl;
		return false;
	}

	idle_notifier_ = wlr_idle_notifier_v1_create(display_);
	seat_->set_idle_notifier(idle_notifier_);
	auto* inhibit = wlr_idle_inhibit_v1_create(display_);
	new_inhibitor_.connect(&inhibit->events.new_inhibitor,
						   handle_new_inhibitor);

	seat_->set_mousebind_handler(
		[this](uint32_t mods, uint32_t button, shell::Client* c) {
			mods &= config::kModMask;
			const config::Action* a = config_.binds.find_mouse(mods, button);
			return a && actions_.run(*a, Ctx{c, true});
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

	shell_->hooks.map = [this](shell::Client* c) { seat_->focus(c); };
	shell_->hooks.unmap = [this](shell::Client* c) {
		remove_toplevel(c);
		queue_window_event(lua::Event::Type::WindowClose, c);
		seat_->cursor()->release(c);
		if(seat_->focused() == c) seat_->refocus(c);
	};
	shell_->hooks.destroy = [this](shell::Client* c) { seat_->forget(c); };
	shell_->hooks.focused = [this]() { return seat_->focused(); };
	shell_->hooks.cursor_pos = [this]() { return seat_->cursor_pos(); };
	shell_->hooks.request_move = [this](shell::Client* c, uint32_t serial) {
		seat_->begin_move(c, serial);
	};
	shell_->hooks.request_resize =
		[this](shell::Client* c, uint32_t edges, uint32_t serial) {
			seat_->begin_resize(c, edges, serial);
		};
	shell_->hooks.default_output = [this]() {
		return outputs_.empty() ? nullptr : outputs_.front()->output;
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
	shell_->hooks.retitled = [this](shell::Client* c) { update_toplevel(c); };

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
		xwayland_ready_.connect(&xwayland_->events.ready,
								handle_xwayland_ready);
		new_xwayland_surface_.connect(&xwayland_->events.new_surface,
									  handle_new_xwayland_surface);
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
		queue_event({.type = lua::Event::Type::Reload});
		return;
	}

	next->config.workspaces = config_.workspaces;

	runtime_ = std::move(next);
	set_lua_host();
	config_ = runtime_->config;
	apply_config();
	notify("uwuwm", "config reloaded");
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

	if(session_)
		spawn("dbus-update-activation-environment --systemd "
			  "WAYLAND_DISPLAY DISPLAY XDG_CURRENT_DESKTOP XDG_SESSION_TYPE "
			  "GTK_CSD");

	for(const auto& cmd : config_.autostart) spawn(cmd);

	queue_event({.type = lua::Event::Type::Startup});

	if(!config_error_.empty())
		notify("uwuwm: config error, using defaults", config_error_, true, 3);

	wl_display_run(display_);
}

void UwUCore::cleanup() {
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

void UwUCore::handle_new_output(wl_listener* listener, void* data) {
	UwUCore* server = wl_container_of(listener, server, new_output_);
	wlr_output* wlr_out = static_cast<wlr_output*>(data);

	if(!wlr_output_init_render(
		   wlr_out, server->allocator_, server->renderer_)) {
		std::cerr << "[ERROR] failed to init render for output" << std::endl;
		return;
	}

	const config::OutputRule* found =
		server->config_.output_rule(wlr_out->name);
	const config::OutputRule rule = found ? *found : config::OutputRule{};

	wlr_output_state state;
	wlr_output_state_init(&state);
	wlr_output_state_set_enabled(&state, rule.enabled);

	if(!rule.enabled) {
		wlr_output_commit_state(wlr_out, &state);
		wlr_output_state_finish(&state);
		return;
	}

	wlr_output_mode* preferred = wlr_output_preferred_mode(wlr_out);
	wlr_output_mode* mode =
		rule.mode ? find_mode(wlr_out, *rule.mode) : preferred;

	if(mode) wlr_output_state_set_mode(&state, mode);
	else if(rule.mode)
		wlr_output_state_set_custom_mode(
			&state,
			rule.mode->width,
			rule.mode->height,
			rule.mode->refresh * 1000 /*fucking normalizing this shit to hz*/);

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

	auto out = std::make_unique<Output>(server, wlr_out);

	out->scene_output = wlr_scene_output_create(server->scene_, wlr_out);
	auto* l_output =
		rule.position
			? wlr_output_layout_add(server->output_layout_,
									wlr_out,
									rule.position->x,
									rule.position->y)
			: wlr_output_layout_add_auto(server->output_layout_, wlr_out);
	wlr_scene_output_layout_add_output(
		server->scene_layout_, l_output, out->scene_output);

	out->frame.connect(&wlr_out->events.frame, handle_frame);
	out->request_state.connect(&wlr_out->events.request_state,
							   handle_request_state);
	out->destroy.connect(&wlr_out->events.destroy, handle_destroy);

	server->outputs_.push_back(std::move(out));
	server->shell_->add_monitor(wlr_out);
	server->update_area();
}

void UwUCore::update_area() {
	if(!shell_) return;
	for(auto& out : outputs_) shell_->arrange_layers(out->output);
	if(lock_) lock_->arrange();
}

void UwUCore::handle_frame(wl_listener* listener, void* data) {
	Output* out = wl_container_of(listener, out, frame);
	auto& shell = out->owner_->shell_;
	const bool busy = shell && shell->tick_animations();
	wlr_scene_output_commit(out->scene_output, nullptr);

	timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	wlr_scene_output_send_frame_done(out->scene_output, &now);

	if(busy) wlr_output_schedule_frame(out->output);
}

void UwUCore::handle_destroy(wl_listener* listener, void*) {
	Output* out = wl_container_of(listener, out, destroy);
	UwUCore* server = out->owner_;
	const bool was_nested = wlr_output_is_wl(out->output);

	wlr_output_layout_remove(server->output_layout_, out->output);
	if(server->shell_) server->shell_->remove_monitor(out->output);

	std::erase_if(server->outputs_,
				  [out](const std::unique_ptr<Output>& output) {
					  return output.get() == out;
				  });

	server->update_area();

	if(was_nested && server->outputs_.empty())
		wl_display_terminate(server->display_);
}

void UwUCore::handle_request_state(wl_listener* listener, void* data) {
	Output* out = wl_container_of(listener, out, request_state);
	auto* event = static_cast<wlr_output_event_request_state*>(data);

	wlr_output_commit_state(event->output, event->state);

	out->owner_->update_area();
}

void UwUCore::handle_new_inhibitor(wl_listener* listener, void* data) {
	UwUCore* self = wl_container_of(listener, self, new_inhibitor_);
	auto* wlr = static_cast<wlr_idle_inhibitor_v1*>(data);

	auto* i = new Inhibitor{.core = self};
	i->destroy.connect(&wlr->events.destroy, handle_inhibitor_destroy);
	++self->inhibitors_;
	wlr_idle_notifier_v1_set_inhibited(self->idle_notifier_, true);
}

void UwUCore::handle_inhibitor_destroy(wl_listener* listener, void*) {
	Inhibitor* i = wl_container_of(listener, i, destroy);
	UwUCore* self = i->core;
	--self->inhibitors_;
	wlr_idle_notifier_v1_set_inhibited(self->idle_notifier_,
									   self->inhibitors_ > 0);
	i->destroy.disconnect();
	delete i;
}

void UwUCore::apply_config() {
	if(config_.client_decorations) unsetenv("GTK_CSD");
	else setenv("GTK_CSD", "0", 1);
	if(seat_) seat_->apply_config(config_);
	if(shell_) shell_->apply_config(config_);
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
	if(auto* f = seat_->focused(); f && f->fullscreen())
		shell_->set_fullscreen(f, false);
	if(auto* n = shell_->neighbor(seat_->focused(), dir)) {
		shell_->reveal(n);
		seat_->focus(n);
	}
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
		shell_->move_to_workspace(c.target, static_cast<size_t>(a.n));
		if(was_focused) seat_->refocus(c.target);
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
		runtime_->call(a.n, under);
	});
	actions_.add("toggle_split", [this](const Action&, const Ctx& c) {
		shell_->toggle_split(c.target);
	});
	actions_.add("ratio", [this](const Action& a, const Ctx& c) {
		shell_->adjust_ratio(c.target, a.n / 100.0f);
	});
	actions_.add("scratchpad_toggle", [this](const Action& a, const Ctx&) {
		if(auto* c = shell_->toggle_scratchpad(a.arg)) seat_->focus(c);
		else seat_->refocus();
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

void UwUCore::handle_set_power_mode(wl_listener* listener, void* data) {
	UwUCore* self = wl_container_of(listener, self, output_power_);
	auto* ev = static_cast<wlr_output_power_v1_set_mode_event*>(data);
	const bool on = ev->mode == ZWLR_OUTPUT_POWER_V1_MODE_ON;

	wlr_output_state state;
	wlr_output_state_init(&state);
	wlr_output_state_set_enabled(&state, on);
	if(!wlr_output_commit_state(ev->output, &state))
		std::cerr << "[ERROR] failed to set power on " << ev->output->name
				  << std::endl;
	else if(on) wlr_output_schedule_frame(ev->output);
	wlr_output_state_finish(&state);
}

void UwUCore::handle_xwayland_ready(wl_listener* listener, void*) {
	UwUCore* self = wl_container_of(listener, self, xwayland_ready_);
	wlr_xwayland_set_seat(self->xwayland_, self->seat_->wlr());

	wlr_xcursor_manager* mgr = wlr_xcursor_manager_create(nullptr, 24);
	if(!mgr) return;
	wlr_xcursor_manager_load(mgr, 1);
	if(wlr_xcursor* cur = wlr_xcursor_manager_get_xcursor(mgr, "default", 1)) {
		wlr_xcursor_image* img = cur->images[0];
		wlr_xwayland_set_cursor(self->xwayland_,
								wlr_xcursor_image_get_buffer(img),
								img->hotspot_x,
								img->hotspot_y);
	}
	wlr_xcursor_manager_destroy(mgr);
}

void UwUCore::handle_new_xwayland_surface(wl_listener* listener, void* data) {
	UwUCore* self = wl_container_of(listener, self, new_xwayland_surface_);
	self->shell_->add_xwayland(static_cast<wlr_xwayland_surface*>(data));
}

}  // namespace uwuwm
