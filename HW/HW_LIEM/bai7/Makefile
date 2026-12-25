CC = gcc
CFLAGS = -Wall -Wextra -Werror -O2 -D_FILE_OFFSET_BITS=64
LDLIBS = -lcrypto

# Thông tin sinh viên để đóng gói nộp bài
# Có thể ghi đè qua lệnh: make zip NAME=HoVaTen MSSV=MaSoSinhVien
NAME ?= NguyenKhacThanhLiem
MSSV ?= 20235764
ZIP_NAME = $(NAME)_$(MSSV)_HW7.zip

all: server client

server: server.c net.c util.c proto.h
	$(CC) $(CFLAGS) -o $@ server.c net.c util.c $(LDLIBS)

client: client.c net.c util.c proto.h
	$(CC) $(CFLAGS) -o $@ client.c net.c util.c $(LDLIBS)

# Biên dịch kèm sanitizer để kiểm tra lỗi bộ nhớ
asan: clean
	$(MAKE) all CFLAGS="$(CFLAGS) -g -fsanitize=address,undefined"

clean:
	rm -f server client *.o *.zip

zip: clean
	zip $(ZIP_NAME) *.c *.h Makefile

.PHONY: all asan clean zip
