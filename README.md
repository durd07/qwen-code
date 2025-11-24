# Libevent Worker Thread Example

This example demonstrates a comprehensive implementation of libevent with worker threads. The architecture follows the pattern requested:

1. An I/O thread handles the listen socket using libevent
2. When new connections arrive, they are assigned to worker threads
3. Worker threads handle the actual client communication.

## Architecture Overview

```
┌─────────────────┐
│   I/O Thread    │
│  (libevent)     │
└─────────┬───────┘
          │ New connections
          ▼
┌─────────────────┐    ┌─────────────────┐
│  Worker Thread  │    │  Worker Thread  │
│      0          │    │      1          │
│ (event base)    │    │ (event base)    │
└─────────────────┘    └─────────────────┘
         │                       │
         ▼                       ▼
   Client Sockets          Client Sockets
```

## How It Works

1. **I/O Thread**: 
   - Uses libevent to listen for incoming connections
   - When a connection arrives, it assigns the connection to a worker thread
   - Uses round-robin distribution to balance load among workers

2. **Worker Threads**:
   - Each worker thread has its own `event_base`
   - Each worker thread runs its own event loop to handle assigned client connections
   - Uses mutex-protected round-robin selection to distribute connections

3. **Connection Handling**:
   - When a new connection is accepted, the I/O thread assigns it directly to a worker's event base
   - The worker thread then handles all I/O for that connection using its own event loop
   - Implements echo functionality to demonstrate bidirectional communication

## Files

- `libevent_worker_thread_example.c` - Main implementation
- `Makefile` - Build configuration
- `README.md` - This file

## Building and Running

```bash
# Build the example
make

# Run the server (default port 8080)
./libevent_worker_thread_example

# Or specify a custom port
./libevent_worker_thread_example 9000
```

## Testing

You can test the server using `telnet` or `nc`:

```bash
# Connect to the server
telnet localhost 8080

# Or using netcat
nc localhost 8080
```

Type some text and press Enter - the server should echo it back to you.

## Key Features

- **Thread-safe connection distribution**: Uses mutex to ensure thread-safe worker selection
- **Event-driven I/O**: Each thread uses libevent for efficient I/O handling
- **Scalable architecture**: Easy to adjust number of worker threads
- **Proper cleanup**: Gracefully handles shutdown and resource cleanup
- **Round-robin load balancing**: Distributes connections evenly among workers

## Threading Model

The implementation uses a hybrid approach:
- The I/O thread accepts connections but doesn't handle client I/O
- Each worker thread handles multiple client connections using its own event loop
- Connection assignment happens immediately upon accept in the I/O thread

This design allows for efficient handling of many concurrent connections while maintaining good separation of concerns between connection acceptance and data processing.
