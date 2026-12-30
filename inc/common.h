#ifndef clox_common_h
#define clox_common_h

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

// #define DEBUG_PRINT_CODE
// #define DEBUG_TRACE_EXECUTION
#define UINT8_COUNT (UINT8_MAX + 1)

// I know this is cursed. Forgive me.
#define loop for (;;)

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef size_t usize;

typedef int8_t i8;
typedef int16_t i16;
typedef int32_t i32;
typedef int64_t i64;
typedef ssize_t isize;

typedef float f32;
typedef double f64;

#endif
