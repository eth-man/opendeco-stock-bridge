# SPDX-License-Identifier: GPL-2.0-only
CC ?= cc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Werror
PREFIX ?= /usr
DESTDIR ?=

.PHONY: all install test test-netns clean

all: ap-ingress-observer

ap-ingress-observer: tools/ap-ingress-observer.c
	$(CC) $(CFLAGS) -o $@ $<

install: ap-ingress-observer
	install -d $(DESTDIR)$(PREFIX)/sbin
	install -m 0755 ap-ingress-observer $(DESTDIR)$(PREFIX)/sbin/opendeco-ap-ingress-observer
	install -m 0755 tools/client-inventory.sh $(DESTDIR)$(PREFIX)/sbin/opendeco-client-inventory

ap-ingress-observer-test: tests/ap-ingress-observer-test.c tools/ap-ingress-observer.c
	$(CC) $(CFLAGS) -Wno-unused-function -o $@ $<

test: ap-ingress-observer-test
	./ap-ingress-observer-test --unit
	python3 tests/client-inventory-test.py

test-netns: ap-ingress-observer-test
	sh tests/run-netns.sh ./ap-ingress-observer-test

clean:
	rm -f ap-ingress-observer ap-ingress-observer-test
