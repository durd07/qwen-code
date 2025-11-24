#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <event2/event.h>
#include <event2/listener.h>
#include <event2/bufferevent.h>
#include <event2/buffer.h>

// Structure to represent a connection
typedef struct {
    int fd;
    struct bufferevent *bev;
    struct event_base *base;
    int worker_id;
} connection_t;

// Structure for worker thread data
typedef struct {
    int id;
    struct event_base *base;
    pthread_t thread;
    struct event *dummy_event;  // Keep-alive event for the event base
} worker_thread_t;

// Global variables
static struct event_base *io_base = NULL;
static struct evconnlistener *listener = NULL;
static worker_thread_t *workers = NULL;
static int num_workers = 4;
static int current_worker = 0;
static pthread_mutex_t worker_mutex = PTHREAD_MUTEX_INITIALIZER;

// Function prototypes
void accept_conn_cb(struct evconnlistener *listener, evutil_socket_t fd,
                    struct sockaddr *addr, int len, void *ptr);
void accept_error_cb(struct evconnlistener *listener, void *ptr);
void read_cb(struct bufferevent *bev, void *ctx);
void write_cb(struct bufferevent *bev, void *ctx);
void event_cb(struct bufferevent *bev, short events, void *ctx);
void *worker_thread_func(void *arg);
void handle_client_in_worker(evutil_socket_t fd, struct sockaddr_in *addr, int worker_id);
void dummy_timeout_cb(evutil_socket_t fd, short event, void *ctx);

int create_socket(int port) {
    int sockfd;
    struct sockaddr_in addr;

    sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd < 0) {
        perror("socket");
        return -1;
    }

    int opt = 1;
    setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (bind(sockfd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(sockfd);
        return -1;
    }

    if (listen(sockfd, 10) < 0) {
        perror("listen");
        close(sockfd);
        return -1;
    }

    printf("Server listening on port %d\n", port);
    return sockfd;
}

void accept_conn_cb(struct evconnlistener *listener, evutil_socket_t fd,
                    struct sockaddr *addr, int len, void *ptr) {
    printf("New connection from %s:%d\n", 
           inet_ntoa(((struct sockaddr_in*)addr)->sin_addr),
           ntohs(((struct sockaddr_in*)addr)->sin_port));

    // Select a worker thread (round-robin)
    pthread_mutex_lock(&worker_mutex);
    int worker_id = current_worker % num_workers;
    current_worker++;
    pthread_mutex_unlock(&worker_mutex);

    printf("Assigning connection to worker thread %d\n", worker_id);

    // Pass the file descriptor to the selected worker thread
    handle_client_in_worker(fd, (struct sockaddr_in*)addr, worker_id);
}

void accept_error_cb(struct evconnlistener *listener, void *ptr) {
    struct event_base *base = evconnlistener_get_base(listener);
    int err = EVUTIL_SOCKET_ERROR();
    fprintf(stderr, "Got an error %d (%s) on the listener. Shutting down.\n", err, evutil_socket_error_to_string(err));
    event_base_loopexit(base, NULL);
}

void read_cb(struct bufferevent *bev, void *ctx) {
    struct evbuffer *input = bufferevent_get_input(bev);
    struct evbuffer *output = bufferevent_get_output(bev);
    
    // Echo the data back to the client
    evbuffer_add_buffer(output, input);
    
    // For demonstration, also print what we received
    char buffer[1024];
    size_t len = evbuffer_copyout(input, buffer, sizeof(buffer) - 1);
    if (len > 0) {
        buffer[len] = '\0';
        printf("Received data: %.*s\n", (int)len, buffer);
    }
}

void write_cb(struct bufferevent *bev, void *ctx) {
    // Write callback - can be used to handle successful writes
    printf("Data written to client\n");
}

void event_cb(struct bufferevent *bev, short events, void *ctx) {
    if (events & BEV_EVENT_ERROR) {
        printf("Error from bufferevent\n");
    }
    if (events & (BEV_EVENT_EOF | BEV_EVENT_ERROR)) {
        printf("Closing connection\n");
        bufferevent_free(bev);
    }
}

void dummy_timeout_cb(evutil_socket_t fd, short event, void *ctx) {
    // This is a dummy callback to keep the event loop running
    // We'll set a recurring timeout that does nothing
    // Since we can't pass the event to itself, we'll just return and let the event
    // be rescheduled automatically since it's EV_PERSIST
}

void *worker_thread_func(void *arg) {
    worker_thread_t *worker = (worker_thread_t *)arg;
    printf("Worker thread %d started with event base\n", worker->id);

    // Add a dummy timeout event to keep the event base active
    struct timeval tv = {1, 0}; // 1 second timeout
    worker->dummy_event = event_new(worker->base, -1, EV_PERSIST, dummy_timeout_cb, NULL);
    event_add(worker->dummy_event, &tv);
    
    // Run the event loop for this worker
    event_base_dispatch(worker->base);
    
    // Clean up the dummy event
    event_free(worker->dummy_event);
    
    printf("Worker thread %d exiting\n", worker->id);
    return NULL;
}

void handle_client_in_worker(evutil_socket_t fd, struct sockaddr_in *addr, int worker_id) {
    printf("Worker thread %d handling client connection fd: %d\n", worker_id, fd);

    // Get the worker's event base
    struct event_base *base = workers[worker_id].base;
    
    // Create a bufferevent for this connection using the worker's event base
    struct bufferevent *bev = bufferevent_socket_new(base, fd, BEV_OPT_CLOSE_ON_FREE);
    if (!bev) {
        fprintf(stderr, "Error constructing bufferevent!\n");
        close(fd);
        return;
    }

    // Set callbacks for the bufferevent
    bufferevent_setcb(bev, read_cb, write_cb, event_cb, NULL);
    bufferevent_enable(bev, EV_READ | EV_WRITE);

    printf("Connection assigned to worker thread %d\n", worker_id);
}

int main(int argc, char **argv) {
    int port = 8080;
    
    if (argc > 1) {
        port = atoi(argv[1]);
    }

    // Initialize libevent for the I/O thread
    io_base = event_base_new();
    if (!io_base) {
        fprintf(stderr, "Could not initialize libevent for I/O thread!\n");
        return 1;
    }

    // Create worker threads with their own event bases
    workers = malloc(num_workers * sizeof(worker_thread_t));
    if (!workers) {
        fprintf(stderr, "Could not allocate memory for workers!\n");
        return 1;
    }

    for (int i = 0; i < num_workers; i++) {
        workers[i].id = i;
        workers[i].base = event_base_new();
        if (!workers[i].base) {
            fprintf(stderr, "Could not create event base for worker %d\n", i);
            return 1;
        }
        
        if (pthread_create(&workers[i].thread, NULL, worker_thread_func, &workers[i]) != 0) {
            perror("pthread_create");
            return 1;
        }
    }

    // Create socket
    int sockfd = create_socket(port);
    if (sockfd < 0) {
        return 1;
    }

    // Create listener - this will run in the I/O thread
    listener = evconnlistener_new(io_base, accept_conn_cb, NULL,
                                 LEV_OPT_REUSEABLE | LEV_OPT_CLOSE_ON_FREE, -1, sockfd);
    if (!listener) {
        fprintf(stderr, "Could not create listener!\n");
        return 1;
    }
    
    evconnlistener_set_error_cb(listener, accept_error_cb);

    printf("Starting I/O thread event loop...\n");
    printf("Worker threads are running in the background\n");
    event_base_dispatch(io_base);

    // Cleanup
    evconnlistener_free(listener);
    event_base_free(io_base);
    
    // Stop and join worker threads
    for (int i = 0; i < num_workers; i++) {
        event_base_loopexit(workers[i].base, NULL);  // Stop the worker's event loop
        pthread_join(workers[i].thread, NULL);
        event_base_free(workers[i].base);
    }
    
    free(workers);

    return 0;
}