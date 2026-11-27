/* Lets the engine's C sources (src/*.c, shared unchanged with the 1.x build and the Schwung module) compile as C++ under the
 * SDK's zig build, which only compiles .cpp files. Each engine file gets a one-line wrapper (src/c_<name>.cpp) that includes this
 * header and then the .c file. Only what C++ rejects is handled here: malloc-family results assigned to typed pointers. */
#pragma once
#include <stdlib.h>
#include <string.h>
struct cxx_mem {
    void *p;
    template <class T> operator T *() const { return static_cast<T *>(p); }
};
static inline cxx_mem cxx_malloc(size_t n) { return cxx_mem{malloc(n)}; }
static inline cxx_mem cxx_calloc(size_t n, size_t m) { return cxx_mem{calloc(n, m)}; }
static inline cxx_mem cxx_realloc(void *q, size_t n) { return cxx_mem{realloc(q, n)}; }
#define malloc(n) cxx_malloc(n)
#define calloc(n, m) cxx_calloc(n, m)
#define realloc(q, n) cxx_realloc(q, n)
