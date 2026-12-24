#pragma once

#define FALSE 0
#define TRUE 1

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static inline int Max(int a, int b) { return a > b ? a : b; }
static inline int Min(int a, int b) { return a > b ? b : a; }
unsigned int BitReverse32(unsigned int value, int bitCount);
static inline int SignExtend32(int value, int bits)
{
	const int shift = 8 * sizeof(int) - bits;
	return (int)((unsigned int)value << shift) >> shift;
}
