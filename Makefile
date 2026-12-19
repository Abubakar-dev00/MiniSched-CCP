# MiniSched - CCP, Operating Systems, Lahore Garrison University
# Group: Abubakar Imran (067), Arham (079), Hassan (066)   Instructor: Sir Haroon
CC      ?= gcc
CFLAGS  ?= -std=c11 -O2 -g -Wall -Wextra -D_GNU_SOURCE -pthread
LDLIBS  ?= -pthread -lrt -lm
SRC      = src

BINS = minisched jobproc monitor submit parstats racelab bbtest dining

all: $(BINS)

minisched: $(SRC)/minisched.c $(SRC)/policies.c $(SRC)/bbuf.c $(SRC)/parstats.c \
           $(SRC)/common.h $(SRC)/sched.h $(SRC)/bbuf.h $(SRC)/parstats.h
	$(CC) $(CFLAGS) -o $@ $(SRC)/minisched.c $(SRC)/policies.c $(SRC)/bbuf.c $(SRC)/parstats.c $(LDLIBS)

jobproc: $(SRC)/jobproc.c
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

monitor: $(SRC)/monitor.c $(SRC)/common.h
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

submit: $(SRC)/submit.c $(SRC)/common.h
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

parstats: $(SRC)/parstats_main.c $(SRC)/parstats.c $(SRC)/parstats.h
	$(CC) $(CFLAGS) -o $@ $(SRC)/parstats_main.c $(SRC)/parstats.c $(LDLIBS)

racelab: $(SRC)/racelab.c
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

bbtest: $(SRC)/bbtest.c $(SRC)/bbuf.c $(SRC)/bbuf.h
	$(CC) $(CFLAGS) -o $@ $(SRC)/bbtest.c $(SRC)/bbuf.c $(LDLIBS)

dining: $(SRC)/dining.c
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

# Rebuild the PDF documents in docs/ (needs pandoc, xelatex, poppler-utils)
docs:
	./docs/source/build_docs.sh

# Required tests: V1-V6 validation + edge cases + IPC/sync checks (about 30 s)
test: all
	./tests/run_tests.sh

# D5: ThreadSanitizer build + race-free runs
tsan:
	./tests/tsan.sh

# D5: 1000-job stress test, 20 runs
stress: all
	./tests/stress.sh

# A5: zombie and orphan demonstration
zombie: all
	./tests/zombie_orphan.sh

# D3: two monitors reading while the scheduler writes
rwtest: all
	./tests/rw_test.sh

# AddressSanitizer + UBSan build used during development
asan:
	$(MAKE) clean
	$(MAKE) all CFLAGS="$(CFLAGS) -O1 -fsanitize=address,undefined -fno-omit-frame-pointer" \
	            LDLIBS="$(LDLIBS) -fsanitize=address,undefined"

clean:
	rm -f $(BINS)
	rm -rf build-tsan tests/out
	rm -f /tmp/ms_cmd

.PHONY: all docs test tsan stress zombie rwtest asan clean
