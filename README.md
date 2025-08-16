# File Synchronization System

A client–server system to keep directories in sync using **TCP sockets**, **threads**, and Linux **inotify**.

## Features
- Server watches a directory (recursively) and notifies clients of changes (create/delete/move).
- Clients update their local sync directory accordingly.
- Per-client ignore list (file extensions).

## Build
```bash
g++ -o server server.cpp -pthread
g++ -o client client.cpp -pthread
