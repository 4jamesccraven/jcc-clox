#ifndef clox_table_h
#define clox_table_h

#include "common.h"
#include "value.h"

typedef struct {
    ObjString* key;
    Value value;
} Entry;

typedef struct {
    usize count;
    usize capacity;
    Entry* entries;
} Table;

void init_table(Table* table);
void free_table(Table* table);
bool table_get(Table* table, ObjString* key, Value* value);
bool table_set(Table* table, ObjString* key, Value value);
bool table_del(Table* table, ObjString* key);
void table_add_all(Table* from, Table* to);
ObjString* table_find_key(Table* table, const char* chars, usize length, u32 hash);

#endif
