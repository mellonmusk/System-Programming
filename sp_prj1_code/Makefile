CC = gcc
CFLAGS = -Wall -g

TARGET = testlib

SRCS = main.c list.c hash.c bitmap.c hex_dump.c debug.c
OBJS = $(SRCS:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f $(OBJS) $(TARGET)