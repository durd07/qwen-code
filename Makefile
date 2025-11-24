CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -pthread
LIBS = -levent -levent_pthreads

TARGET = libevent_worker_thread_example
SOURCE = libevent_worker_thread_example.c

$(TARGET): $(SOURCE)
	$(CC) $(CFLAGS) -o $(TARGET) $(SOURCE) $(LIBS)

clean:
	rm -f $(TARGET)

install-deps:
	apt-get update && apt-get install -y libevent-dev

.PHONY: clean install-deps