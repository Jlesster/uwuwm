.PHONY: all clean compile setup test install

all: compile

clean:
	rm -rf builddir

compile:
	meson compile -C builddir

setup: clean
	meson setup builddir -Dbuildtype=debugoptimized \
	-Db_lto=true --prefix=/usr

test: compile
	WLR_NO_HARDWARE_CURSORS=1 WLR_BACKENDS=wayland ./builddir/uwuwm

install:
	sudo meson install -C builddir --skip-subprojects
