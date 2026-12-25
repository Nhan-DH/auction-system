CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -D_DEFAULT_SOURCE -D_GNU_SOURCE
TARGET = resolver
SRCS = main.c network_utils.c resolver.c cloudflare_filter.c
OBJS = $(SRCS:.c=.o)
LDFLAGS = -lresolv
HEADERS = network_utils.h resolver.h cloudflare_filter.h

ifeq ($(origin NAME), environment)
ifeq ($(NAME),khanhnq)
NAME = NguyenKhacThanhLiem
endif
endif
NAME ?= NguyenKhacThanhLiem
MSSV ?= 20235764
ZIP_NAME = $(NAME)_$(MSSV)_HW2.zip

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

%.o: %.c $(HEADERS)
	$(CC) $(CFLAGS) -c $< -o $@

run: $(TARGET)
	./$(TARGET) google.com

clean:
	rm -f $(OBJS) $(TARGET) *.zip

zip: clean
	zip -r $(ZIP_NAME) *.c *.h Makefile

test: $(TARGET)
	bash grade_hw2.sh ./$(TARGET)

.PHONY: all run clean zip test
