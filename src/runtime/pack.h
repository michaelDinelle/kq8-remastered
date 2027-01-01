// The game's files, packed in the finished app without losing a bit: blood/small makes them, and here they read as they were, while the game runs.
#pragma once
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
struct Packed;
using Packed_ = std::shared_ptr<Packed>;
Packed_ look_packed(const char *path);                           // none if this is an ordinary file
int64_t packed_size(const Packed &);                             // how long it really is
bool is_sound(const Packed &);                                   // slow to unpack
bool read_packed(Packed &, int64_t at, uint8_t *to, int64_t n);  // a part of it
FILE *open_packed(const char *path);                             // to read; any other file as fopen(path, "rb") does
int64_t size_packed(const char *path, int64_t size);             // how long it really is; size: what the system says
bool same_inside(const char *a, const char *b);                  // whatever way each of them is packed

void soon(Packed_, const std::string &path, const std::string &root); // somebody opened it: get its world ready, if this is the first we see of it
struct Arriving; // a whole file on its way into memory: the game goes on meanwhile, and waits only for the part it wants next
Arriving *arrive(Packed_, uint8_t *to);
void wait_for(Arriving *, int64_t from, int64_t n);
void stop(Arriving *); // comes back when nothing is written any more


// Sierra's game copies a whole world to the disk before it is played. What it copies stays packed.
extern std::string packed_store;                       // where data/small.store is
bool copy_packed(const char *from, const char *to);    // false if it is an ordinary file, or something went wrong
bool copy_ticket(FILE *in, FILE *out);                 // false if an archive has the real thing here
void unpack_here(const char *path);                    // before somebody writes to it
void shrink_folder(const std::string &folder);         // gives tickets for what an older version left there
