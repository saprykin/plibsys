/*
 * The MIT License
 *
 * Copyright (C) 2016-2026 Alexander Saprykin <saprykin.spb@gmail.com>
 *
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files (the
 * 'Software'), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice shall be
 * included in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED 'AS IS', WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
 * CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

#include <string.h>
#include <stdlib.h>

#include "pmem.h"
#include "pcryptohash-sha3.h"

struct PHashSHA3_ {
	union buf_ {
		puchar	buf[200];
		puint64 buf_w[25];
	} buf;
	puint64 hash[25];

	puint32 len;
	puint32 block_size;
};

static const puint64 pp_crypto_hash_sha3_K[] = {
	P_UINT64_C (0x0000000000000001), P_UINT64_C (0x0000000000008082), P_UINT64_C (0x800000000000808A),
	P_UINT64_C (0x8000000080008000), P_UINT64_C (0x000000000000808B), P_UINT64_C (0x0000000080000001),
	P_UINT64_C (0x8000000080008081), P_UINT64_C (0x8000000000008009), P_UINT64_C (0x000000000000008A),
	P_UINT64_C (0x0000000000000088), P_UINT64_C (0x0000000080008009), P_UINT64_C (0x000000008000000A),
	P_UINT64_C (0x000000008000808B), P_UINT64_C (0x800000000000008B), P_UINT64_C (0x8000000000008089),
	P_UINT64_C (0x8000000000008003), P_UINT64_C (0x8000000000008002), P_UINT64_C (0x8000000000000080),
	P_UINT64_C (0x000000000000800A), P_UINT64_C (0x800000008000000A), P_UINT64_C (0x8000000080008081),
	P_UINT64_C (0x8000000000008080), P_UINT64_C (0x0000000080000001), P_UINT64_C (0x8000000080008008)};

static void pp_crypto_hash_sha3_swap_bytes (puint64 *data, puint words);
static void pp_crypto_hash_sha3_keccak_permutate (PHashSHA3 *ctx);
static void pp_crypto_hash_sha3_process (PHashSHA3 *ctx, const puint64 *data);
#ifndef PLIBSYS_IS_BIGENDIAN
static void pp_crypto_hash_sha3_process_bytes (PHashSHA3 *ctx, const puchar *data);
#endif
static PHashSHA3 *pp_crypto_hash_sha3_new_internal (puint bits);

#define P_SHA3_SHL(val, shift) ((val) << (shift))
#define P_SHA3_ROTL(val, shift) (P_SHA3_SHL(val, shift) | ((val) >> (64 - (shift))))

static void
pp_crypto_hash_sha3_swap_bytes (puint64 *data, puint words)
{
#ifndef PLIBSYS_IS_BIGENDIAN
	P_UNUSED (data);
	P_UNUSED (words);
#else
	while (words-- > 0) {
		*data = PUINT64_TO_LE (*data);
		++data;
	}
#endif
}

/* Fused Keccak-f[1600] permutation with 2-round unrolling and lane complementing
 * (lanes 1, 2, 8, 12, 17, 20 stored complemented to reduce bitwise NOT ops in chi;
 * see [Keccak Implementation Overview, Section 2.1]). */
static void
pp_crypto_hash_sha3_keccak_permutate (PHashSHA3 *ctx)
{
	puint	i;
	puint64 Aba, Abe, Abi, Abo, Abu;
	puint64 Aga, Age, Agi, Ago, Agu;
	puint64 Aka, Ake, Aki, Ako, Aku;
	puint64 Ama, Ame, Ami, Amo, Amu;
	puint64 Asa, Ase, Asi, Aso, Asu;
	puint64 Eba, Ebe, Ebi, Ebo, Ebu;
	puint64 Ega, Ege, Egi, Ego, Egu;
	puint64 Eka, Eke, Eki, Eko, Eku;
	puint64 Ema, Eme, Emi, Emo, Emu;
	puint64 Esa, Ese, Esi, Eso, Esu;
	puint64 BCa, BCe, BCi, BCo, BCu;
	puint64 Da, De, Di, Do, Du;

	Aba = ctx->hash[0];
	Abe = ~ctx->hash[1];
	Abi = ~ctx->hash[2];
	Abo = ctx->hash[3];
	Abu = ctx->hash[4];
	Aga = ctx->hash[5];
	Age = ctx->hash[6];
	Agi = ctx->hash[7];
	Ago = ~ctx->hash[8];
	Agu = ctx->hash[9];
	Aka = ctx->hash[10];
	Ake = ctx->hash[11];
	Aki = ~ctx->hash[12];
	Ako = ctx->hash[13];
	Aku = ctx->hash[14];
	Ama = ctx->hash[15];
	Ame = ctx->hash[16];
	Ami = ~ctx->hash[17];
	Amo = ctx->hash[18];
	Amu = ctx->hash[19];
	Asa = ~ctx->hash[20];
	Ase = ctx->hash[21];
	Asi = ctx->hash[22];
	Aso = ctx->hash[23];
	Asu = ctx->hash[24];

	for (i = 0; i < 24; i += 2) {
		/* Round i: A -> E */
		BCa = Aba ^ Aga ^ Aka ^ Ama ^ Asa;
		BCe = Abe ^ Age ^ Ake ^ Ame ^ Ase;
		BCi = Abi ^ Agi ^ Aki ^ Ami ^ Asi;
		BCo = Abo ^ Ago ^ Ako ^ Amo ^ Aso;
		BCu = Abu ^ Agu ^ Aku ^ Amu ^ Asu;

		Da = BCu ^ P_SHA3_ROTL (BCe, 1);
		De = BCa ^ P_SHA3_ROTL (BCi, 1);
		Di = BCe ^ P_SHA3_ROTL (BCo, 1);
		Do = BCi ^ P_SHA3_ROTL (BCu, 1);
		Du = BCo ^ P_SHA3_ROTL (BCa, 1);

		Aba ^= Da;
		BCa = Aba;
		Age ^= De;
		BCe = P_SHA3_ROTL (Age, 44);
		Aki ^= Di;
		BCi = P_SHA3_ROTL (Aki, 43);
		Amo ^= Do;
		BCo = P_SHA3_ROTL (Amo, 21);
		Asu ^= Du;
		BCu = P_SHA3_ROTL (Asu, 14);
		Eba = BCa ^ (BCe | BCi) ^ pp_crypto_hash_sha3_K[i];
		Ebe = BCe ^ ((~BCi) | BCo);
		Ebi = BCi ^ (BCo & BCu);
		Ebo = BCo ^ (BCu | BCa);
		Ebu = BCu ^ (BCa & BCe);

		Abo ^= Do;
		BCa = P_SHA3_ROTL (Abo, 28);
		Agu ^= Du;
		BCe = P_SHA3_ROTL (Agu, 20);
		Aka ^= Da;
		BCi = P_SHA3_ROTL (Aka, 3);
		Ame ^= De;
		BCo = P_SHA3_ROTL (Ame, 45);
		Asi ^= Di;
		BCu = P_SHA3_ROTL (Asi, 61);
		Ega = BCa ^ (BCe | BCi);
		Ege = BCe ^ (BCi & BCo);
		Egi = BCi ^ (BCo | (~BCu));
		Ego = BCo ^ (BCu | BCa);
		Egu = BCu ^ (BCa & BCe);

		Abe ^= De;
		BCa = P_SHA3_ROTL (Abe, 1);
		Agi ^= Di;
		BCe = P_SHA3_ROTL (Agi, 6);
		Ako ^= Do;
		BCi = P_SHA3_ROTL (Ako, 25);
		Amu ^= Du;
		BCo = P_SHA3_ROTL (Amu, 8);
		Asa ^= Da;
		BCu = P_SHA3_ROTL (Asa, 18);
		Eka = BCa ^ (BCe | BCi);
		Eke = BCe ^ (BCi & BCo);
		Eki = BCi ^ ((~BCo) & BCu);
		Eko = (~BCo) ^ (BCu | BCa);
		Eku = BCu ^ (BCa & BCe);

		Abu ^= Du;
		BCa = P_SHA3_ROTL (Abu, 27);
		Aga ^= Da;
		BCe = P_SHA3_ROTL (Aga, 36);
		Ake ^= De;
		BCi = P_SHA3_ROTL (Ake, 10);
		Ami ^= Di;
		BCo = P_SHA3_ROTL (Ami, 15);
		Aso ^= Do;
		BCu = P_SHA3_ROTL (Aso, 56);
		Ema = BCa ^ (BCe & BCi);
		Eme = BCe ^ (BCi | BCo);
		Emi = BCi ^ ((~BCo) | BCu);
		Emo = (~BCo) ^ (BCu & BCa);
		Emu = BCu ^ (BCa | BCe);

		Abi ^= Di;
		BCa = P_SHA3_ROTL (Abi, 62);
		Ago ^= Do;
		BCe = P_SHA3_ROTL (Ago, 55);
		Aku ^= Du;
		BCi = P_SHA3_ROTL (Aku, 39);
		Ama ^= Da;
		BCo = P_SHA3_ROTL (Ama, 41);
		Ase ^= De;
		BCu = P_SHA3_ROTL (Ase, 2);
		Esa = BCa ^ ((~BCe) & BCi);
		Ese = (~BCe) ^ (BCi | BCo);
		Esi = BCi ^ (BCo & BCu);
		Eso = BCo ^ (BCu | BCa);
		Esu = BCu ^ (BCa & BCe);

		/* Round i + 1: E -> A */
		BCa = Eba ^ Ega ^ Eka ^ Ema ^ Esa;
		BCe = Ebe ^ Ege ^ Eke ^ Eme ^ Ese;
		BCi = Ebi ^ Egi ^ Eki ^ Emi ^ Esi;
		BCo = Ebo ^ Ego ^ Eko ^ Emo ^ Eso;
		BCu = Ebu ^ Egu ^ Eku ^ Emu ^ Esu;

		Da = BCu ^ P_SHA3_ROTL (BCe, 1);
		De = BCa ^ P_SHA3_ROTL (BCi, 1);
		Di = BCe ^ P_SHA3_ROTL (BCo, 1);
		Do = BCi ^ P_SHA3_ROTL (BCu, 1);
		Du = BCo ^ P_SHA3_ROTL (BCa, 1);

		Eba ^= Da;
		BCa = Eba;
		Ege ^= De;
		BCe = P_SHA3_ROTL (Ege, 44);
		Eki ^= Di;
		BCi = P_SHA3_ROTL (Eki, 43);
		Emo ^= Do;
		BCo = P_SHA3_ROTL (Emo, 21);
		Esu ^= Du;
		BCu = P_SHA3_ROTL (Esu, 14);
		Aba = BCa ^ (BCe | BCi) ^ pp_crypto_hash_sha3_K[i + 1];
		Abe = BCe ^ ((~BCi) | BCo);
		Abi = BCi ^ (BCo & BCu);
		Abo = BCo ^ (BCu | BCa);
		Abu = BCu ^ (BCa & BCe);

		Ebo ^= Do;
		BCa = P_SHA3_ROTL (Ebo, 28);
		Egu ^= Du;
		BCe = P_SHA3_ROTL (Egu, 20);
		Eka ^= Da;
		BCi = P_SHA3_ROTL (Eka, 3);
		Eme ^= De;
		BCo = P_SHA3_ROTL (Eme, 45);
		Esi ^= Di;
		BCu = P_SHA3_ROTL (Esi, 61);
		Aga = BCa ^ (BCe | BCi);
		Age = BCe ^ (BCi & BCo);
		Agi = BCi ^ (BCo | (~BCu));
		Ago = BCo ^ (BCu | BCa);
		Agu = BCu ^ (BCa & BCe);

		Ebe ^= De;
		BCa = P_SHA3_ROTL (Ebe, 1);
		Egi ^= Di;
		BCe = P_SHA3_ROTL (Egi, 6);
		Eko ^= Do;
		BCi = P_SHA3_ROTL (Eko, 25);
		Emu ^= Du;
		BCo = P_SHA3_ROTL (Emu, 8);
		Esa ^= Da;
		BCu = P_SHA3_ROTL (Esa, 18);
		Aka = BCa ^ (BCe | BCi);
		Ake = BCe ^ (BCi & BCo);
		Aki = BCi ^ ((~BCo) & BCu);
		Ako = (~BCo) ^ (BCu | BCa);
		Aku = BCu ^ (BCa & BCe);

		Ebu ^= Du;
		BCa = P_SHA3_ROTL (Ebu, 27);
		Ega ^= Da;
		BCe = P_SHA3_ROTL (Ega, 36);
		Eke ^= De;
		BCi = P_SHA3_ROTL (Eke, 10);
		Emi ^= Di;
		BCo = P_SHA3_ROTL (Emi, 15);
		Eso ^= Do;
		BCu = P_SHA3_ROTL (Eso, 56);
		Ama = BCa ^ (BCe & BCi);
		Ame = BCe ^ (BCi | BCo);
		Ami = BCi ^ ((~BCo) | BCu);
		Amo = (~BCo) ^ (BCu & BCa);
		Amu = BCu ^ (BCa | BCe);

		Ebi ^= Di;
		BCa = P_SHA3_ROTL (Ebi, 62);
		Ego ^= Do;
		BCe = P_SHA3_ROTL (Ego, 55);
		Eku ^= Du;
		BCi = P_SHA3_ROTL (Eku, 39);
		Ema ^= Da;
		BCo = P_SHA3_ROTL (Ema, 41);
		Ese ^= De;
		BCu = P_SHA3_ROTL (Ese, 2);
		Asa = BCa ^ ((~BCe) & BCi);
		Ase = (~BCe) ^ (BCi | BCo);
		Asi = BCi ^ (BCo & BCu);
		Aso = BCo ^ (BCu | BCa);
		Asu = BCu ^ (BCa & BCe);
	}

	ctx->hash[0]  = Aba;
	ctx->hash[1]  = ~Abe;
	ctx->hash[2]  = ~Abi;
	ctx->hash[3]  = Abo;
	ctx->hash[4]  = Abu;
	ctx->hash[5]  = Aga;
	ctx->hash[6]  = Age;
	ctx->hash[7]  = Agi;
	ctx->hash[8]  = ~Ago;
	ctx->hash[9]  = Agu;
	ctx->hash[10] = Aka;
	ctx->hash[11] = Ake;
	ctx->hash[12] = ~Aki;
	ctx->hash[13] = Ako;
	ctx->hash[14] = Aku;
	ctx->hash[15] = Ama;
	ctx->hash[16] = Ame;
	ctx->hash[17] = ~Ami;
	ctx->hash[18] = Amo;
	ctx->hash[19] = Amu;
	ctx->hash[20] = ~Asa;
	ctx->hash[21] = Ase;
	ctx->hash[22] = Asi;
	ctx->hash[23] = Aso;
	ctx->hash[24] = Asu;
}

static void
pp_crypto_hash_sha3_process (PHashSHA3 *ctx, const puint64 *data)
{
	puint i;
	puint qwords = ctx->block_size >> 3;

	for (i = 0; i < qwords; ++i)
		ctx->hash[i] ^= data[i];

	/* Make the Keccak permutation */
	pp_crypto_hash_sha3_keccak_permutate (ctx);
}

#ifndef PLIBSYS_IS_BIGENDIAN
static void
pp_crypto_hash_sha3_process_bytes (PHashSHA3 *ctx, const puchar *data)
{
	puint	i;
	puint	qwords = ctx->block_size >> 3;
	puint64 word;

	for (i = 0; i < qwords; ++i) {
		memcpy (&word, data + (psize) i * sizeof (word), sizeof (word));
		ctx->hash[i] ^= word;
	}

	/* Make the Keccak permutation */
	pp_crypto_hash_sha3_keccak_permutate (ctx);
}
#endif

static PHashSHA3 *
pp_crypto_hash_sha3_new_internal (puint bits)
{
	PHashSHA3 *ret;

	if (P_UNLIKELY ((ret = p_malloc0 (sizeof (PHashSHA3))) == NULL))
		return NULL;

	ret->block_size = (1600 - bits * 2) / 8;

	return ret;
}

void
p_crypto_hash_sha3_reset (PHashSHA3 *ctx)
{
	memset (ctx->buf.buf, 0, 200);
	memset (ctx->hash, 0, sizeof (ctx->hash));

	ctx->len = 0;
}

PHashSHA3 *
p_crypto_hash_sha3_224_new (void)
{
	return pp_crypto_hash_sha3_new_internal (224);
}

PHashSHA3 *
p_crypto_hash_sha3_256_new (void)
{
	return pp_crypto_hash_sha3_new_internal (256);
}

PHashSHA3 *
p_crypto_hash_sha3_384_new (void)
{
	return pp_crypto_hash_sha3_new_internal (384);
}

PHashSHA3 *
p_crypto_hash_sha3_512_new (void)
{
	return pp_crypto_hash_sha3_new_internal (512);
}

void
p_crypto_hash_sha3_update (PHashSHA3 *ctx, const puchar *data, psize len)
{
	puint32 left;
	puint32 to_fill;

	left	= ctx->len;
	to_fill = ctx->block_size - left;

	if (left && (puint64) len >= to_fill) {
		memcpy (ctx->buf.buf + left, data, to_fill);
		pp_crypto_hash_sha3_swap_bytes (ctx->buf.buf_w, ctx->block_size >> 3);
		pp_crypto_hash_sha3_process (ctx, ctx->buf.buf_w);

		data += to_fill;
		len -= to_fill;
		left = 0;
	}

	while (len >= ctx->block_size) {
#ifndef PLIBSYS_IS_BIGENDIAN
		pp_crypto_hash_sha3_process_bytes (ctx, data);
#else
		memcpy (ctx->buf.buf, data, ctx->block_size);
		pp_crypto_hash_sha3_swap_bytes (ctx->buf.buf_w, ctx->block_size >> 3);
		pp_crypto_hash_sha3_process (ctx, ctx->buf.buf_w);
#endif
		data += ctx->block_size;
		len -= ctx->block_size;
	}

	if (len > 0)
		memcpy (ctx->buf.buf + left, data, len);

	ctx->len = left + (puint32) len;
}

void
p_crypto_hash_sha3_finish (PHashSHA3 *ctx)
{
	memset (ctx->buf.buf + ctx->len, 0, ctx->block_size - ctx->len);
	ctx->buf.buf[ctx->len] |= 0x06;
	ctx->buf.buf[ctx->block_size - 1] |= 0x80;

	pp_crypto_hash_sha3_swap_bytes (ctx->buf.buf_w, ctx->block_size >> 3);
	pp_crypto_hash_sha3_process (ctx, ctx->buf.buf_w);

	pp_crypto_hash_sha3_swap_bytes (ctx->hash, (100 - (ctx->block_size >> 2)) >> 3);
}

const puchar *
p_crypto_hash_sha3_digest (PHashSHA3 *ctx)
{
	return (const puchar *) ctx->hash;
}

void
p_crypto_hash_sha3_free (PHashSHA3 *ctx)
{
	p_free (ctx);
}
