#pragma once
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
static inline unsigned heap_caps_get_free_size(int) { return 0; }
static inline unsigned heap_caps_get_largest_free_block(int) { return 0; }
