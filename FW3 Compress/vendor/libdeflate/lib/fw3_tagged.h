/* FW3 level-1 two-way match finder. Positions include the history prefix.
 * Each 32-bit record holds an absolute 24-bit position and eight low hash
 * bits disjoint from the bucket number. Invalid records have position
 * 0xffffff. A tag hit always requires full key and distance verification. */
#include "x86/cpu_features.h"

static forceinline void
fw3_record(u64 *tab, u32 pos, u32 h)
{
	u64 *slot = tab + (h >> 17);
	*slot = (*slot << 32) | ((h & 255) << 24) | pos;
}

static forceinline u32
fw3_find(u64 *tab, const u8 *base, const u8 *p, u32 h, u32 max_len, u32 *off)
{
	u32 pos = (u32)(p - base);
	u64 *slot = tab + (h >> 17), v = *slot;
	u32 a = (u32)v, b = (u32)(v >> 32), t = h & 255;
	u32 best = 0;
	*slot = (v << 32) | (t << 24) | pos;
	if ((a >> 24) == t) {
		u32 d = pos - (a & 0xffffff);
		if (d && d < MATCHFINDER_WINDOW_SIZE &&
		    load_u32_unaligned(p) == load_u32_unaligned(p - d)) {
			best = fw3_extend4(p, p - d, max_len);
			*off = d;
			if (best >= 32)
				return best;
		}
	}
	if ((b >> 24) == t) {
		u32 d = pos - (b & 0xffffff);
		if (d && d < MATCHFINDER_WINDOW_SIZE &&
		    load_u32_unaligned(p) == load_u32_unaligned(p - d)) {
			u32 n = fw3_extend4(p, p - d, max_len);
			if (n > best) {
				best = n;
				*off = d;
			}
		}
	}
	return best;
}

/* Compute rolling keys in parallel. Commit in input order so collisions
 * inside the vector leave exactly the same two records as scalar inserts. */
static forceinline void
fw3_span(u64 *tab, const u8 *base, const u8 *p, u32 n)
{
	while (n >= 16) {
		__m256i w = _mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i *)p));
		const __m256i mask = _mm256_setr_epi8(
			0,1,2,3, 1,2,3,4, 2,3,4,5, 3,4,5,6,
			4,5,6,7, 5,6,7,8, 6,7,8,9, 7,8,9,10);
		w = _mm256_mullo_epi32(_mm256_shuffle_epi8(w, mask),
				       _mm256_set1_epi32(0x1E35A7BD));
#define FW3_RECORD(i) fw3_record(tab, (u32)(p - base) + i, _mm256_extract_epi32(w, i))
		FW3_RECORD(0); FW3_RECORD(1); FW3_RECORD(2); FW3_RECORD(3);
		FW3_RECORD(4); FW3_RECORD(5); FW3_RECORD(6); FW3_RECORD(7);
#undef FW3_RECORD
		p += 8;
		n -= 8;
	}
	while (n--) {
		fw3_record(tab, (u32)(p - base), get_unaligned_le32(p) * 0x1E35A7BDu);
		++p;
	}
}

static __declspec(noinline) void
fw3_tagged(struct libdeflate_compressor *restrict c, const u8 *in, size_t n,
	   struct deflate_output_bitstream *os, size_t history)
{
	const u8 *p = in, *end = in + n, *base = in - history;
	u64 *tab = c->p.f.tags;
	STATIC_ASSERT(HT_MATCHFINDER_HASH_ORDER == 15);
	STATIC_ASSERT(HT_MATCHFINDER_BUCKET_SIZE == 2);
	STATIC_ASSERT(HT_MATCHFINDER_REQUIRED_NBYTES == 5);
	memset(tab, 0xff, sizeof(c->p.f.tags));
	/* fastest_range starts with next_hash == 0. */
	tab[0] = (tab[0] << 32) | ((get_unaligned_le32(base) * 0x1E35A7BDu) << 24);
	if (history)
		fw3_span(tab, base, base + 1, (u32)history - 1);
	do {
		const u8 *begin = p, *literals = p;
		const u8 *limit = choose_max_block_end(p, end, FAST_SOFT_MAX_BLOCK_LENGTH);
		struct deflate_sequence *seq = c->p.f.sequences;
		deflate_begin_sequences(c, seq);
		do {
			u32 remaining = (u32)(end - p), offset, length;
			if (remaining < 5) {
				while (p < end)
					++c->freqs.litlen[*p++];
				break;
			}
			length = p == base ? 0 : fw3_find(tab, base, p,
				get_unaligned_le32(p) * 0x1E35A7BDu,
				MIN(remaining, DEFLATE_MAX_MATCH_LEN), &offset);
			if (!length) {
				++c->freqs.litlen[*p++];
				continue;
			}
			seq->litrunlen_and_length = (u32)(p - literals);
			deflate_choose_match(c, length, offset, false, &seq);
			if (remaining >= length + 5) {
				/* Earlier periodic keys are overwritten twice. */
				u32 skip = MIN(length - 1, 2 * offset + 3);
				fw3_span(tab, base, p + length - skip, skip);
			}
			p += length;
			literals = p;
		} while (p < limit && seq < &c->p.f.sequences[FAST_SEQ_STORE_LENGTH]);
		seq->litrunlen_and_length = (u32)(p - literals);
		deflate_finish_block(c, os, begin, p - begin, c->p.f.sequences, p == end);
	} while (p != end && !os->overflow);
}
