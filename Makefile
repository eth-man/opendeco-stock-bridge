# SPDX-License-Identifier: GPL-2.0-only
CC ?= cc
AR ?= ar
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Werror
PREFIX ?= /usr
DESTDIR ?=

.PHONY: all install test test-netns clean

all: ap-ingress-observer libopendeco-topology.a

ap-ingress-observer: tools/ap-ingress-observer.c
	$(CC) $(CFLAGS) -o $@ $<

topology.o: lib/topology.c lib/topology.h
	$(CC) $(CFLAGS) -c -o $@ lib/topology.c

libopendeco-topology.a: topology.o
	$(AR) rcs $@ $<

install: ap-ingress-observer libopendeco-topology.a
	install -d $(DESTDIR)$(PREFIX)/sbin
	install -m 0755 ap-ingress-observer $(DESTDIR)$(PREFIX)/sbin/opendeco-ap-ingress-observer
	install -m 0755 tools/client-inventory.sh $(DESTDIR)$(PREFIX)/sbin/opendeco-client-inventory
	install -d $(DESTDIR)$(PREFIX)/include/opendeco $(DESTDIR)$(PREFIX)/lib
	install -m 0644 lib/topology.h $(DESTDIR)$(PREFIX)/include/opendeco/topology.h
	install -m 0644 libopendeco-topology.a $(DESTDIR)$(PREFIX)/lib/libopendeco-topology.a

ap-ingress-observer-test: tests/ap-ingress-observer-test.c tools/ap-ingress-observer.c
	$(CC) $(CFLAGS) -Wno-unused-function -o $@ $<

topology-test: tests/topology-test.c libopendeco-topology.a
	$(CC) $(CFLAGS) -Ilib -o $@ tests/topology-test.c libopendeco-topology.a

test: ap-ingress-observer-test topology-test
	./ap-ingress-observer-test --unit
	./topology-test
	python3 tests/client-inventory-test.py

test-netns: ap-ingress-observer-test
	sh tests/run-netns.sh ./ap-ingress-observer-test

clean:
	rm -f ap-ingress-observer ap-ingress-observer-test topology-test topology.o libopendeco-topology.a
