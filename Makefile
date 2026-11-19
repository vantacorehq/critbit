CC ?= gcc
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -O2

.PHONY: test clean

test: critbit_test
	./critbit_test

critbit_test: critbit.c critbit_test.c critbit.h
	$(CC) $(CFLAGS) -o critbit_test critbit.c critbit_test.c

clean:
	rm -f critbit_test
