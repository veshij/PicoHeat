#pragma once
// Deterministic sequence for test vectors only.
inline uint32_t get_rand_32(){static uint32_t n=0;return ++n;}
