CC ?= cc
AR ?= ar
CFLAGS ?= -std=c11 -Wall -Wextra -Wpedantic
ARFLAGS = rcs

OBJECTS = libDisk.o tinyFS.o
LIBRARY = libtinyfs.a

.PHONY: all clean

all: $(LIBRARY)

$(LIBRARY): $(OBJECTS)
	$(AR) $(ARFLAGS) $@ $^

libDisk.o: libDisk.c libDisk.h

tinyFS.o: tinyFS.c tinyFS.h libDisk.h

clean:
	rm -f $(OBJECTS) $(LIBRARY)
