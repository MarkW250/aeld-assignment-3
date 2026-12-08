
APP = "aesdsocket"
CC ?= $(CROSS_COMPILE)gcc

USE_AESD_CHAR_DEVICE ?= 1

CFLAGS ?= -Wall -Werror -g -DUSE_AESD_CHAR_DEVICE=$(USE_AESD_CHAR_DEVICE)
CFLAGS += -I../aesd-char-driver
LDFLAGS ?=


all: $(APP)

$(APP): aesdsocket.c
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

clean:
	rm -f $(APP)
	rm -f valgrind-out.txt
