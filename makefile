.PHONY: all clean compile setup test

all: compile

clean:
	rm -rf builddir

compile:
	meson compile -C builddir

setup: clean
	meson setup builddir

test: compile
	WLR_NO_HARDWARE_CURSORS=1 WLR_BACKENDS=wayland ./builddir/uwuwm
