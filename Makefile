CC ?= cc
AR ?= ar
CFLAGS ?= -std=c11 -Wall -Wextra -Wpedantic
LDLIBS += -lcrypto
ARFLAGS = rcs

OBJECTS = libDisk.o tinyFS.o
LIBRARY = libtinyfs.a

.PHONY: all clean

all: $(LIBRARY) demo

$(LIBRARY): $(OBJECTS)
	$(AR) $(ARFLAGS) $@ $^

demo: demo.o $(OBJECTS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

demo.o: demo.c tinyFS.h tinyFS_errno.h libDisk.h

libDisk.o: libDisk.c libDisk.h

tinyFS.o: tinyFS.c tinyFS.h tinyFS_errno.h libDisk.h

clean:
	rm -f $(OBJECTS) demo.o $(LIBRARY) demo
