MODULE := src/os/unix/r77

MODULE_OBJS := \
	src/os/unix/r77/OSystemR77.o \
	src/os/unix/r77/SettingsR77.o \
	src/os/unix/r77/OverclockDialog.o \
	src/os/unix/r77/R77Hardware.o

MODULE_TEST_OBJS =

MODULE_DIRS += \
	src/os/unix/r77

# Include common rules
include $(srcdir)/common.rules
