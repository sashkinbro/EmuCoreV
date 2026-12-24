#pragma once

#include "utility.h"
#include <string.h>

typedef struct {
	const unsigned char * Buffer;
	int Size; // bytes; everything behind reads as zero
	int Position;
} BitReaderCxt;

// Make MSVC compiler happy. Leave const in for value parameters

void InitBitReaderCxt(BitReaderCxt* br, const void * buffer, int size);
void AlignPosition(BitReaderCxt* br, const unsigned int multiple);

// Near the end of the data, where eight bytes at once would be too many
int PeekIntFallback(BitReaderCxt* br, int bitCount);

// These are read hundreds of times per frame, so they are part of the loops that use them. At most 32 bits.
static inline int PeekInt(BitReaderCxt* br, const int bits)
{
	const int byteIndex = br->Position / 8;
	if (byteIndex > br->Size - 8)
		return PeekIntFallback(br, bits);

	unsigned long long value;
	memcpy(&value, (const unsigned char*)br->Buffer + byteIndex, sizeof(value));
	value = __builtin_bswap64(value) << (br->Position % 8);
	return (int)(value >> 1 >> (63 - bits)); // no bits at all: 0
}

static inline int ReadInt(BitReaderCxt* br, const int bits)
{
	const int value = PeekInt(br, bits);
	br->Position += bits;
	return value;
}

static inline int ReadSignedInt(BitReaderCxt* br, const int bits)
{
	const int value = PeekInt(br, bits);
	br->Position += bits;
	return SignExtend32(value, bits);
}

static inline int ReadOffsetBinary(BitReaderCxt* br, const int bits)
{
	const int offset = 1 << (bits - 1);
	const int value = PeekInt(br, bits) - offset;
	br->Position += bits;
	return value;
}
