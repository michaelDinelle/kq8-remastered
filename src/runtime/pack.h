// The game's big files, packed in the finished app without losing a bit: tools/pack.py makes them, and here they read as they were.
#pragma once
#include <cstdint>
#include <cstdio>
#include <vector>
FILE *open_packed(const char *path);                       // to read; any other file as fopen(path, "rb") does
int open_packed_fd(const char *path);                      // the same for read and lseek; -1 if the file is not packed
bool read_packed(const char *path, std::vector<uint8_t> &); // all at once, on every core; false if there is no such file
int64_t size_packed(const char *path, int64_t size);       // how long it really is; size: what the system says
