#pragma once
#include <cstddef>
#include <cstdint>
struct Asset { const char *path, *type; const uint8_t *data; size_t size; };
extern const Asset ASSETS[];
extern const int ASSET_COUNT;
