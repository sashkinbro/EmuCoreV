// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// The inverse transform in single precision, four values at a time (compiler vectors: the same code for ARM and the host tests).
// The original did it one double at a time; the output has 16 bits, the difference is below 0.1 of its smallest step.
#include "imdct.h"
#include "tables.h"
#include <string.h>

typedef float Float4 __attribute__((vector_size(16)));

static inline Float4 Load(const float* p) { Float4 v; memcpy(&v, p, sizeof(v)); return v; }
static inline void Store(float* p, Float4 v) { memcpy(p, &v, sizeof(v)); }
static inline Float4 Reverse(Float4 v) { return __builtin_shufflevector(v, v, 3, 2, 1, 0); }
#define LOW_HALVES(a, b) __builtin_shufflevector(a, b, 0, 1, 4, 5)
#define HIGH_HALVES(a, b) __builtin_shufflevector(a, b, 2, 3, 6, 7)
#define EVEN(a, b) __builtin_shufflevector(a, b, 0, 2, 4, 6)
#define ODD(a, b) __builtin_shufflevector(a, b, 1, 3, 5, 7)
#define ZIP_LOW(a, b) __builtin_shufflevector(a, b, 0, 4, 1, 5)
#define ZIP_HIGH(a, b) __builtin_shufflevector(a, b, 2, 6, 3, 7)

// value[] holds the real parts and after them the imaginary parts of half as many complex numbers
static void Dct4(const int bits, const float* input, float* output)
{
	const int size = 1 << bits;
	const int half = size / 2;
	const float* sinTable = SinTables[bits];
	const float* cosTable = CosTables[bits];
	float value[MAX_FRAME_SAMPLES];
	float* const re = value;
	float* const im = value + half;

	for (int i = 0; i < half; i += 4)
	{
		const Float4 a = EVEN(Load(input + 2 * i), Load(input + 2 * i + 4));
		const Float4 b = Reverse(ODD(Load(input + size - 2 * i - 8), Load(input + size - 2 * i - 4)));
		const Float4 sin = Load(sinTable + i);
		const Float4 cos = Load(cosTable + i);
		Store(re + i, a * cos + b * sin);
		Store(im + i, a * sin - b * cos);
	}

	for (int part = half / 2, partBits = bits - 2; part >= 4; part /= 2, partBits--)
	{
		sinTable = SinTables[partBits];
		cosTable = CosTables[partBits];
		for (int front = 0; front < half; front += 2 * part)
		{
			for (int i = front, t = 0; t < part; i += 4, t += 4)
			{
				const Float4 re0 = Load(re + i), re1 = Load(re + i + part);
				const Float4 im0 = Load(im + i), im1 = Load(im + i + part);
				const Float4 a = re0 - re1, b = im0 - im1;
				const Float4 sin = Load(sinTable + t), cos = Load(cosTable + t);
				Store(re + i, re0 + re1);
				Store(im + i, im0 + im1);
				Store(re + i + part, a * cos + b * sin);
				Store(im + i + part, a * sin - b * cos);
			}
		}
	}

	// the last two steps: parts of two numbers and of one
	const Float4 sin2 = { SinTables[1][0], SinTables[1][1], SinTables[1][0], SinTables[1][1] };
	const Float4 cos2 = { CosTables[1][0], CosTables[1][1], CosTables[1][0], CosTables[1][1] };
	const float sin1 = SinTables[0][0], cos1 = CosTables[0][0];
	for (int i = 0; i < half; i += 8)
	{
		Float4 re0 = Load(re + i), re1 = Load(re + i + 4), im0 = Load(im + i), im1 = Load(im + i + 4);
		Float4 reFront = LOW_HALVES(re0, re1), reBack = HIGH_HALVES(re0, re1);
		Float4 imFront = LOW_HALVES(im0, im1), imBack = HIGH_HALVES(im0, im1);
		Float4 a = reFront - reBack, b = imFront - imBack;
		reFront += reBack;
		imFront += imBack;
		reBack = a * cos2 + b * sin2;
		imBack = a * sin2 - b * cos2;

		// reFront = numbers 0 1 4 5, reBack = 2 3 6 7: the even ones against the odd ones, order 0 4 2 6
		const Float4 reEven = EVEN(reFront, reBack), reOdd = ODD(reFront, reBack);
		const Float4 imEven = EVEN(imFront, imBack), imOdd = ODD(imFront, imBack);
		a = reEven - reOdd;
		b = imEven - imOdd;
		const Float4 reSum = __builtin_shufflevector(reEven + reOdd, reEven, 0, 2, 1, 3);
		const Float4 imSum = __builtin_shufflevector(imEven + imOdd, imEven, 0, 2, 1, 3);
		Float4 reTurned = a * cos1 + b * sin1;
		Float4 imTurned = a * sin1 - b * cos1;
		reTurned = __builtin_shufflevector(reTurned, reTurned, 0, 2, 1, 3);
		imTurned = __builtin_shufflevector(imTurned, imTurned, 0, 2, 1, 3);
		Store(re + i, ZIP_LOW(reSum, reTurned));
		Store(re + i + 4, ZIP_HIGH(reSum, reTurned));
		Store(im + i, ZIP_LOW(imSum, imTurned));
		Store(im + i + 4, ZIP_HIGH(imSum, imTurned));
	}

	const unsigned char* const place = ShuffleTables[bits];
	for (int i = 0; i < size; i++)
	{
		output[i] = value[place[i]];
	}
}

void RunImdct(Mdct* mdct, const float* input, float* output)
{
	const int size = 1 << mdct->Bits;
	const int half = size / 2;
	const float* window = ImdctWindow[mdct->Bits - 6];
	float* previous = mdct->ImdctPrevious;
	float dct[MAX_FRAME_SAMPLES];

	Dct4(mdct->Bits, input, dct);

	for (int i = 0; i < half; i += 4)
	{
		Store(output + i, Load(window + i) * Load(dct + half + i) + Load(previous + i));
		Store(output + half + i, -(Load(window + half + i) * Reverse(Load(dct + size - 4 - i))) - Load(previous + half + i));
		Store(previous + i, -Reverse(Load(window + size - 4 - i) * Load(dct + half - 4 - i)));
		Store(previous + half + i, Reverse(Load(window + half - 4 - i)) * Load(dct + i));
	}
}
