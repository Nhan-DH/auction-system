CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -D_DEFAULT_SOURCE -D_GNU_SOURCE -O2

# Thông tin sinh viên để đóng gói nộp bài
# Có thể ghi đè qua lệnh: make zip NAME=HoVaTen MSSV=MaSoSinhVien
NAME ?= NguyenKhacThanhLiem
MSSV ?= 20235764
ZIP_NAME = $(NAME)_$(MSSV)_HW6.zip

all: server client

server: server.c protocol.h
	$(CC) $(CFLAGS) -o $@ $< -lcrypto

client: client.c protocol.h
	$(CC) $(CFLAGS) -o $@ $< -lcrypto

clean:
	rm -f server client *.zip

zip: clean
	zip $(ZIP_NAME) *.c *.h Makefile

.PHONY: all clean zip
