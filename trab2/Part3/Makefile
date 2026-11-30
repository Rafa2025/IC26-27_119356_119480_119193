# Lossy image codec (Part 3)
#
#   make            build the programs
#   make test       unit tests
#   make san        build with address + undefined-behaviour sanitizers (san/ folder)
#   make clean
#
# Generic: every .c file except *_main.c and test_*.c is part of the codec, and
# every test_*.c is a unit-test program. Part 2's imgfile.c (image I/O) is
# compiled from ../Part2.
#
# No -march=native and no floating-point contraction: the same floats on any
# machine (decision L13).

CC      ?= gcc
CFLAGS  ?= -O3 -Wall -Wextra -std=c11
CFLAGS  += -ffp-contract=off -I../Part2
OMP     ?= -fopenmp
LDLIBS  = -lm
SANFLAGS = -O1 -g -Wall -Wextra -std=c11 -ffp-contract=off -I../Part2 \
           -fsanitize=address,undefined -fno-omit-frame-pointer

SRC     = $(filter-out %_main.c test_%.c,$(wildcard *.c)) ../Part2/imgfile.c
HDR     = $(wildcard *.h) ../Part2/imgfile.h
UNITS   = $(patsubst %.c,%,$(wildcard test_*.c))
BIN     = img_lossy_enc img_lossy_dec img_lossy_probe

all: $(BIN)

img_lossy_%: %_main.c $(SRC) $(HDR)
	$(CC) $(CFLAGS) $(OMP) -o $@ $< $(SRC) $(LDLIBS)

test_%: test_%.c $(SRC) $(HDR)
	$(CC) $(CFLAGS) $(OMP) -o $@ $< $(SRC) $(LDLIBS)

san: $(addprefix san/,$(BIN) $(UNITS))

san/img_lossy_%: %_main.c $(SRC) $(HDR)
	@mkdir -p san
	$(CC) $(SANFLAGS) $(OMP) -o $@ $< $(SRC) $(LDLIBS)

san/test_%: test_%.c $(SRC) $(HDR)
	@mkdir -p san
	$(CC) $(SANFLAGS) $(OMP) -o $@ $< $(SRC) $(LDLIBS)

test: all $(UNITS)
	@for t in $(UNITS); do echo "== $$t"; ./$$t || exit 1; done

clean:
	rm -rf $(BIN) $(UNITS) san

.PHONY: all san test clean
