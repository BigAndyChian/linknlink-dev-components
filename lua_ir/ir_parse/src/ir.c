#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ir_types.h"


inline void no_log(const char *msg, ...);

#if defined(UNIT_TEST) || defined(DATA_ONE) || defined(PROTOCOL_ONE)
#	ifndef DEBUG
#		define DEBUG
#	endif
#endif

#ifdef DEBUG
#define LOG                                   dbg_log
#else
#define LOG                                   no_log
#endif

#define LOGX                                  no_log

#ifdef EXE
#define EXELOG                                dbg_log
#else
#define EXELOG                                no_log
#endif

#ifdef DEBUG
#define XMARK()                               printf("line: %d\n", __LINE__)
#else
#define XMARK()
#endif

#define WIDTHFROMBITS(bits)                   (bits == 2 ? 1 : (bits == 4 ? 2 : (bits == 8 ? 3 : (bits == 16 ? 4 : -1))))
#define BITSFROMWIDTH(w)                      (w == 1 ? 2 : (w == 2 ? 4 : (w == 3 ? 8 : (w == 4 ? 16 : -1))))

#define MAX_RAW_LENGTH                         4096
#define BUFSIZE                                4096


IR_PROTOCOL *sProtocols = nullptr;
uint32 sProtocolCount = 0;


// static local functions
static void dumpirdata(IRData *ir);
static BOOL is_level_equal(IR_LEVEL *lhs, IR_LEVEL *rhs);
static BOOL match(uint32 a, uint32 b, uint32 tolerance);
static BOOL check_complement(uint32 c1, uint32 c2, int length);
static BOOL check_code(uint32 c1, uint32 c2, int length, IR_CODE_CHECKER cc);
static BOOL match_pattern(IR_LEVEL_TYPE *pclt, uint32 *pd, uint32 **pp, uint32 * const e, IR_PATTERN *pattern, IR_LEVEL *next1, IR_LEVEL *next2, IR_LEVEL *next3, IR_LEVEL *next4);
static void get_next_levels(IR_LEVEL **pp1, IR_LEVEL **pp2, IR_LEVEL **pp3, IR_LEVEL **pp4, IR_COMPONENT *next_component, IR_PROTOCOL *protocol);
static uint32 match_protocol(uint32 **from, uint32 *durations, uint32 length, IR_PROTOCOL *protocol, uint32 data[IRCOMPONENTSIZE]);
static BOOL parser_set_data(IRData *irdata, IR_PROTOCOL *protocol, uint32 data[IRCOMPONENTSIZE]);
static int parser_common(IRData *irdata, uint32 *durations, uint32 length);
static int convert_raw_to_durations(uint8 *raw, uint32 length, uint32 *durations);
static int convert_durations_to_raw(uint32 *durations, uint32 dlen, uint8 *raw, uint32 rlen);
static BOOL check_pattern(IR_PATTERN *pattern);
static BOOL check_patterns(uint32 count, uint32 size, IR_PATTERN *patterns);
static BOOL check_protocol(IR_PROTOCOL *ip);
static BOOL end_with_high(IR_PROTOCOL *ip);
static BOOL end_with_stop(IR_PROTOCOL *ip);
static void dumpduration(uint32 *ds, size_t length);
static IR_PROTOCOL* search_protocol(const char *name);
int convert_raw2durations(uint8 *raw, uint32 *durations, uint32 length);
static void dbg_log(const char *msg, ...);


static void dumpirdata(IRData *ir) {
	IR_PROTOCOL *pf = nullptr;
	int i;
	for (i = 0; i < sProtocolCount; ++ i) {
		if (strcmp((sProtocols + i)->name, ir->name) == 0) {
			pf = sProtocols + i;
			break;
		}
	}
	const char *types[] = {
		"cst1", "cst2", "ct1", "ct2", "d1", "d2", "s1", "s2", "cmd1", "cmd2", "ext1", "ext2",
	};

	printf("%16s:\t", pf->name);
	int offset = 0;
	for (i = 0; i < pf->componentCount; ++ i) {
		IR_COMPONENT *c = pf->components + i;
		int bc = c->bitCount;
		if (bc == 0) {
			continue;
		}
		if (c->type < CT_DATA_BEGIN || c->type > CT_DATA_END) {
			continue;
		}

#ifdef IR_4_NORMAL
		printf("[%s: ", types[c->type - CT_DATA_BEGIN]);
		uint64 v = ir->value;
		v >>= offset;
		v <<= (64 - bc);
		v >>= (64 - bc);
#elif defined(IR_4_AC)
		uint32 v = ir->data[i];
#endif
		printf("0x%04X ", (uint32)v);

		offset += c->bitCount;
	}
#ifdef IR_4_NORMAL
	printf("Toggle: %s - Repeat: %d time(s) - Interval: %dus\n", ir->toggle ? "Y" : "N", ir->repeat, ir->interval);
#endif
}

static BOOL is_level_equal(IR_LEVEL *lhs, IR_LEVEL *rhs) {
	if (lhs == nullptr || rhs == nullptr) {
		return FALSE;
	}
	return lhs->type == rhs->type && lhs->duration == rhs->duration && lhs->tolerance == rhs->tolerance;
}

// 红码数据与协议范围比较
// check whether two data are equal.
static BOOL match(uint32 a, uint32 b, uint32 tolerance) {
	if (a == b) {
		return TRUE;
	} else {
		int max = a > b ? a : b;
		int min = a > b ? b : a;
		return max <= min + tolerance ? TRUE : FALSE;
	}
}

// return 'TRUE' means OK (c1 is the complement of c2 and vice versa)
static BOOL check_complement(uint32 c1, uint32 c2, int length) {
	//assert(length <= 32);
	return (c1 ^ c2) == (0xffffffff >> (32 - length)) ? TRUE : FALSE;
}

static BOOL check_code(uint32 c1, uint32 c2, int length, IR_CODE_CHECKER cc) {
	if (cc == CC_DONTCHECK) {
		return TRUE;
	} else if (cc == CC_EQUAL && c1 == c2) {
		return TRUE;
	} else if (cc == CC_COMPLEMENT && check_complement(c1, c2, length)) {
		return TRUE;
	}
	return FALSE;
}

#define FLIP_IR_LEVEL_TYPE(lt)  do {\
	(lt) = (lt) == LT_HIGH ? LT_LOW : LT_HIGH; \
} while(0)

static BOOL match_pattern(IR_LEVEL_TYPE *pclt, uint32 *pd, uint32 **pp, uint32 * const e, IR_PATTERN *pattern, IR_LEVEL *next1, IR_LEVEL *next2, IR_LEVEL *next3, IR_LEVEL *next4) {
	int i;
	LOG("match pattern: d = %d, next d = %d, pattern->part[0].duration = %d, next1: %d, next2: %d, next3: %d, next4: %d", *pd, **pp, pattern->part->duration, next1 ? next1->duration : -1, next2 ? next2->duration : -1, next3 ? next3->duration : -1, next4 ? next4->duration : -1);
//	LOG("---- pattern->count = %d ----\n", pattern->count);
	for (i = 0; i < pattern->count; ++ i) {
		IR_LEVEL *pl = pattern->part + i;
		if (*pclt != pl->type) {
			LOG("type doesn't match: expected: %d but get %d", pl->type, *pclt);
			return FALSE;
		}

		if (!match(*pd, pl->duration, pl->tolerance)) {
			LOG("Duration: %d, pl->duration: %d, tolerance: %d", *pd, pl->duration, pl->tolerance);
			if (i == pattern->count - 1 && (*pd > pl->duration + pl->tolerance)) {

				if (next1 == nullptr && next2 == nullptr && next3 == nullptr && next4 == nullptr) { // the last one (no component anymore)
					*pd = 10000000;
					return TRUE;
				}

#if 1
				IR_LEVEL *nexts[] = {next1, next2, next3, next4};
				for (int j = 0; j < COUNTOF(nexts); ++ j) {
					IR_LEVEL *n = nexts[j];
					if (n == nullptr) {
						break;
					}
					if (n->type == *pclt && match(*pd, pl->duration + n->duration, pl->tolerance + n->tolerance)) {
						*pd = n->duration;
						return TRUE;
					}
				}
				for (int j = 0; j < COUNTOF(nexts); ++ j) {
					IR_LEVEL *n = nexts[j];
					if (n == nullptr) {
						break;
					}
					if (n->type == *pclt && (*pd > pl->duration + n->duration)) {
						*pd -= pl->duration;
						return TRUE;
					}
				}
#else

				if (next1 == nullptr && next2 == nullptr && next3 == nullptr && next4 == nullptr) { // the last one (no component anymore)
					*pd = 10000000;
					return TRUE;
				} else if (next1 && next1->type == *pclt && match(*pd, pl->duration + next1->duration, pl->tolerance + next1->tolerance)) {
					*pd = next1->duration;
					return TRUE;
				} else if (next2 && next2->type == *pclt && match(*pd, pl->duration + next2->duration, pl->tolerance + next2->tolerance)) {
					*pd = next2->duration;
					return TRUE;
				} else if (next1 && next1->type == *pclt && (*pd > pl->duration + next1->duration)) {
					*pd -= pl->duration;
					return TRUE;
				} else if (next2 && next2->type == *pclt && (*pd > pl->duration + next2->duration)) {
					*pd -= pl->duration;
					return TRUE;
				}
#endif
			}
			LOG("Pattern match failed: d=%d but need %d (t: %d), part[%d], left: %d, next1: %d, next2: %d", *pd, pl->duration, pl->tolerance, i, e - *pp, next1 ? next1->duration : -1, next2 ? next2->duration : -1);
			return FALSE;
		}

		if (*pp == e) {
			if (i == pattern->count - 1) {
				*pd = 10000000;
				return TRUE;
			} else {
				return FALSE;
			}
		}
		*pd = **pp;
		*pp = *pp + 1;
		FLIP_IR_LEVEL_TYPE(*pclt);
		LOGX("Match part %d, and next duration is %d", i, *pd);
	}
	return TRUE;
}

static void get_next_levels(IR_LEVEL **pp1, IR_LEVEL **pp2, IR_LEVEL **pp3, IR_LEVEL **pp4,
                            IR_COMPONENT *next_component, IR_PROTOCOL *protocol) {
	*pp1 = *pp2 = *pp3 = *pp4 = nullptr;
	if (next_component == nullptr) {
		return;
	} else if (next_component->bitCount == 0) {
		*pp1 = protocol->paddings[next_component->index].part;
#ifdef IR_4_NORMAL
	} else if (next_component->type == CT_TOGGLE) { // toggle
		*pp1 = protocol->toggle[0].part;
		if (!is_level_equal(*pp1, protocol->toggle[1].part)) {
			*pp2 = protocol->toggle[1].part;
		}
#endif
	} else { // bits
		*pp1 = protocol->bit[0].part;
		int i = 1;
		for (; i < protocol->bitCount; ++ i) {
#if 0
			if (!is_level_equal(*pp1, protocol->bit[i].part)) {
				if (*pp2 == nullptr) {
					*pp2 = protocol->bit[i].part;
				} else {
					//assert(FALSE && "Too many 'nexts'");
				}
			}
#else
			if (!is_level_equal(*pp1, protocol->bit[i].part) && *pp2 == nullptr) {
				*pp2 = protocol->bit[i].part;
			} else if (!is_level_equal(*pp1, protocol->bit[i].part)
			        && !is_level_equal(*pp2, protocol->bit[i].part) && *pp3 == nullptr) {
				*pp3 = protocol->bit[i].part;
			} else if (!is_level_equal(*pp1, protocol->bit[i].part)
			        && !is_level_equal(*pp2, protocol->bit[i].part)
			        && !is_level_equal(*pp3, protocol->bit[i].part) && *pp4 == nullptr) {
				*pp4 = protocol->bit[i].part;
			} else {
				if (*pp1 != nullptr && *pp2 != nullptr && *pp3 != nullptr && *pp4 != nullptr) {
					//assert(FALSE && "Too many 'nexts'");
				}
			}
#endif
		}
	}
}

#define BEFORE_MATCH_PATTERN() do {\
	clt2 = clt;\
	d2 = d;\
	p2 = p;\
} while(0)

#define AFTER_MATCH_PATTERN_SUCCEED() do {\
	clt = clt2;\
	d = d2;\
	p = p2;\
} while(0)


// "from" used to get where the frame is really start
// durations = len(code)的数组
// length = len(code)
// pf = 协议长度+i
// data = 长度为64的数组
// **from = nullptr
static uint32 match_protocol(uint32 **from, uint32 *durations, uint32 length, IR_PROTOCOL *protocol, uint32 data[IRCOMPONENTSIZE]) {
	LOG("match_protocol: durations length = %d, start from: %d", length, *durations);
	// assert(length > 2);
	if (length <= 2) {
		return 0;
	}

	// p = durations[len(code)]
    // s = durations[len(code)]
    // *p2 = nullptr
	uint32 *p = durations, *s = durations, *p2;
    // e = 数组通过指针移位
	uint32 * const e = durations + length;

	if (from != nullptr) {
		*from = p; // save 'p' as the frame really starts
	}
    // d = 遍历durations[len(code)]
	uint32 d = *p ++; // 'd' is always the value should be processed in this round.
	                  // and 'p' always points to the next value, just like the 'PC' register of 80x86
	uint32 d2;
    // 标示高低电平
	IR_LEVEL_TYPE clt = LT_HIGH; // always the level type of 'd'
	IR_LEVEL_TYPE clt2;
	int i;
    // protocol->componentCount 取对应协议内的全部数据长度 比如TCL-2是32
	for (i = 0; i < protocol->componentCount; ++ i) {
		uint32 *pdata = data + i; // 数组通过指针移位
		*pdata = 0;
		IR_COMPONENT *component = protocol->components + i;
		IR_COMPONENT *next_component = i == protocol->componentCount - 1 ? nullptr : component + 1;
		IR_LEVEL *next1 = nullptr, *next2 = nullptr, *next3 = nullptr, *next4 = nullptr;
        // bitCount = 2
        // 元素为0的情况
		if (component->bitCount == 0) { // padding
			// 逐位计算
            get_next_levels(&next1, &next2, &next3, &next4, next_component, protocol);
			IR_PATTERN *pat = protocol->paddings + component->index;
			BEFORE_MATCH_PATTERN();
			if (!match_pattern(&clt2, &d2, &p2, e, pat, next1, next2, next3, next4)) {
				if (i == 0) { // search for the pattern
					int j = 0;
					while(p < e && j ++ < 10) {
						if (from != nullptr) {
							*from = p; // update 'from'
						}
						d = *p++;
						FLIP_IR_LEVEL_TYPE(clt);
						BEFORE_MATCH_PATTERN();
						if (match_pattern(&clt2, &d2, &p2, e, pat, next1, next2, next3, next4)) {
							s = p - 1;
							break;
						}
					}
					if (p == e || j >= 10) {
						LOG("Can't find the header!");
						return 0;
					}
				} else {
					LOG("Match component[%d] (padding) failed!", i);
					return 0;
				}
			}
            // 匹配成功 数据反转
			AFTER_MATCH_PATTERN_SUCCEED();
			LOG("Matched : i = %d", i);
            // 元素非0的情况
		} else {
			*pdata = 0;
			int j = 0;
			if (component->type == CT_STOP) {
				uint32 totalTime = 0;
				uint32 *ss = s;
				while (ss != p - 1) {
					totalTime += *ss ++;
				}

				if (e == p /* the last one */
				   || (d + totalTime > protocol->tf) /* the stop is low level, it can longer than the spec */
				   || match(protocol->tf - totalTime, d, protocol->tf / 5)
				   ) {
					return p - durations;
				} else {
					LOG("total: %d, d: %d, tf: %d, remain: %ld, used: %ld\n", totalTime, d, protocol->tf, e - p, p - s);
					LOG("STOP bit match failed");
					return 0;
				}
			}

			for (;j < component->bitCount;) {
				LOG("matching durations[%d] = %d", p - durations, d);
				get_next_levels(&next1, &next2, &next3, &next4, j == component->bitCount - 1 ? next_component : component, protocol);
#ifdef IR_4_NORMAL
				int bittype = component->type == CT_TOGGLE ? protocol->toggleCount : protocol->bitCount;
				IR_PATTERN *bits = component->type == CT_TOGGLE ? protocol->toggle : protocol->bit;
#elif defined(IR_4_AC)
				int bittype = protocol->bitCount;
				IR_PATTERN *bits = protocol->bit;
#endif
				int width = WIDTHFROMBITS(bittype);
				if (width == -1) {
					// doesn't support now.
					LOG("bittype(%d) is not supported now.", bittype);
					return 0;
				}
				uint8 k = 0;
				for (; k < (uint8)bittype; ++ k) {
					BEFORE_MATCH_PATTERN();
					if (match_pattern(&clt2, &d2, &p2, e, bits + k, next1, next2, next3, next4)) {
						AFTER_MATCH_PATTERN_SUCCEED();
						LOG("Pattern matched: component[%d], bits[%d], value = %d, used: %ld", i, j, k, p - s);
						*pdata |= protocol->endian == BE_LF ? (k << j) : (k << (component->bitCount - j - width));
						break;
					}
				}
				if (k == (uint8)bittype) {
					LOG("Protocol match failed: component[%d], bits[%d], bittype = %d", i, j, bittype);
					return 0;
				}

				j += width;
			}
		}
	}

#ifdef DEBUG
	for (i = 0; i < protocol->componentCount; ++ i) {
		LOG("-- (%d): 0x%08x\n", i, data[i]);
	}
#endif
	return p - durations - 1; // p = p2, and p2 is the next of next value (d2 is the next one)
}

static BOOL parser_set_data(IRData *irdata, IR_PROTOCOL *protocol, uint32 data[IRCOMPONENTSIZE]) {
	memset(irdata, 0, sizeof(IRData));

	// 1. check validation
	const int count = (int)CT_DATA_END - (int)CT_DATA_BEGIN + 1;
	uint32 code[CT_COUNT] = {0};
	int len[CT_COUNT / 2] = {0};
	int i = 0;
	uint64 value = 0;
	int bitcount = 0;
	for (i = 0; i < protocol->componentCount; ++ i) {
		IR_COMPONENT *c = protocol->components + i;
		if (c->bitCount == 0) {
			continue;
		}
#ifdef IR_4_NORMAL
		int type = (int)c->type;
		if (type > (int)CT_DATA_END || type < (int)CT_DATA_BEGIN) {
			continue;
		}
		int index = type - CT_DATA_BEGIN;

		code[index] = data[i];
		if (protocol->checkers[index/2] != CC_DONTCHECK && len[index/2] != 0 && len[index/2] != c->bitCount) {
			//assert(FALSE && "template error!");
			return FALSE;
		}
		len[index/2] = c->bitCount;

		uint64 v = data[i];
		value |= (v << bitcount);
		bitcount += c->bitCount;
#elif defined (IR_4_AC)
		irdata->data[i] = data[i];
#endif
	}

#ifdef IR_4_NORMAL
	for (i = 0; i < count / 2; ++ i) {
		if (len[i] > 0 && !check_code(code[2 * i], code[2 * i + 1], len[i], protocol->checkers[i])) {
			LOG("check code(%d) failed (0x%08x - 0x%08x)\n", i, code[i], code[i + 1]);
			return FALSE;
		}
	}
#endif

	// 2. set data
#ifdef  IR_4_NORMAL
	irdata->©protocol->name;
#else
  irdata->name[0] = 0;
  strcpy(irdata->name, protocol->name);
#endif
	irdata->toggle = FALSE;
	for (i = 0; i < protocol->componentCount; ++ i) {
		if (protocol->components[i].bitCount == 1 && protocol->components[i].type == CT_TOGGLE) {
			irdata->toggle = TRUE;
			break;
		}
	}
	irdata->value = value;
	irdata->repeat = 1;
	irdata->interval = 0;
	return TRUE;
}

// 解析公共部分
static BOOL parser_common(IRData *irdata, uint32 *durations, uint32 length) {
    int i = 0;
    // sProtocolCount是协议的长度
	for (i = 0; i < sProtocolCount; ++ i) {
// 不会走这里 不存在宏定义PROTOCOL_ONE
#ifdef PROTOCOL_ONE
		if (i != PROTOCOL_ONE) {
			continue;
		}
#endif
        // IRCOMPONENTSIZE = 64
		uint32 data[IRCOMPONENTSIZE] = {0};
		IR_PROTOCOL *pf = sProtocols + i;
		if (pf->name[0] == '.') {
			continue; // it is a repeat code
		}

		LOG("\n\nmatch protocol: %s", pf->name);
#if 0
        // 协议匹配
        // durations = len(code)的数组
        // length = len(code)
        // pf = 协议长度+i
        // data = 长度为64的数组
		if (match_protocol(nullptr, durations, length, pf, data)) {
			if (parser_set_data(irdata, pf, data)) {
				return TRUE;
			}
			continue;
		}
#endif

		uint32 *p = durations;
		uint32 len = match_protocol(nullptr, p, length, pf, data);
//        printf("match_protocol len----%d\n", len);

		if (len == 0 || !parser_set_data(irdata, pf, data)) {
			continue; // not match
		}
		LOG("length: %d, len: %d\n", length, len);

		// now try to match repeat code
		if (end_with_high(pf) && !end_with_stop(pf)) {
			irdata->interval = p[len ++];
			LOG("\n\n\ninterval: %d\n\n\n", irdata->interval);
		}
		IR_PROTOCOL *pf2 = nullptr;
		if (pf->repeatName[0] != 0) {
			pf2 = search_protocol(pf->repeatName);
			if (pf2 == NULL) {
				//assert(FALSE);
				pf2 = pf;
			}
		}
		if (pf2 == nullptr) {
			pf2 = pf;
		}
		while(length > len + 2) {
			length -= len;
			p += len;
			len = match_protocol(nullptr, p, length, pf2, data);
			if (len == 0) {
				if (pf2 != pf) {
					pf2 = pf;
					len = match_protocol(nullptr, p, length, pf2, data);
					if (len == 0) {
						break;
					}
				} else {
					break;
				}
			}
			if (pf2 != pf) { // it is a repeat code
				irdata->repeat ++;
			} else {
				IRData ird;
				if (parser_set_data(&ird, pf, data) && ird.value == irdata->value) {
					irdata->repeat ++;
				} else {
					EXELOG("code doesn't match\n\n");
					break;
				}
			}

			if (end_with_high(pf) && !end_with_stop(pf)) {
				++ len;
			}
		}

		irdata->count = pf->componentCount;

		#ifdef IRCODE_PARSE_TEST
		extern void vPortEnterCritical( void );
		extern void vPortExitCritical( void );
		static bool LUAT_DEBUG_PRINTlag;
		if(!LUAT_DEBUG_PRINTlag)
		{
			LUAT_DEBUG_PRINTlag = true;
			vPortEnterCritical();
			unsigned int * p = (unsigned int *)pf;
			RmLUAT_DEBUG_PRINT("\n\n@@@@@@@@@@@@find protocol:%s\n", pf->name);
			for(int i=0; i<sizeof(IR_PROTOCOL)/4; i++)
				RmLUAT_DEBUG_PRINT("%u, ", p[i]);
			RmLUAT_DEBUG_PRINT("\n\n");
			vPortExitCritical();
		}
		#endif

		return TRUE;
	}
	return FALSE;
}


typedef BOOL (*ir_protocol_parser)(IRData *irdata, uint32 *durations, uint32 length);
static ir_protocol_parser parsers[] = {
	parser_common,
};


typedef struct _IRHeader {
	uint16        frequency;
	uint16        length;
	uint8         data[0];
} IRHeader;
// 38khz转为电频波形码
static int convert_raw_to_durations(uint8 *raw, uint32 length, uint32 *durations) {
    /*
        raw=code
        length=len(code)
        irdata = [("name", c_char * 32),
                  ("count", c_uint32),
                  ("data", c_uint32 * 64),
                  ("value", c_uint64),
                  ("toggle", c_bool),
                  ("repeat", c_int),
                  ("interval", c_int)]
        durations=[len(code)]{}
     */
    // 第一次操作redcode
	IRHeader *ph = (IRHeader *)raw;
	LOG("ph->length: %d\n", ph->length);
	if (ph->length > length - 4) {
		EXELOG("ph->length: %d, length = %d", ph->length, length);
		//assert(ph->length <= (length - 4));
		return -1;
	}
    // durationLength初始化为len(code)
    // 周期长度为红码长度
	uint32 durationsLength = ph->length;
    // s初始化为红码数据所在地址
    // 第二次操作redcode
	uint8 *s = ph->data;
	uint8 *e = s + ph->length;
	int i = 0;

#ifdef DEBUG
	LOG("------------------\n");
	for (int k = 0; k < ph->length; ++ k) {
        printf("%d, ", ph->data[k]);
	}
	LOG("\n------------------\n");
#endif

#ifdef DEBUG
	EXELOG("Durations:\t");
	printf("\n\t\t");
	int current = 0;
	int line = 8;
#endif
    // 第三次操作redcode
	while(s < e) {
        // 同python中code2level逻辑
        // 数组波形码转为电频波形码 38khz->16进制
		if (*s > 0) {
			durations[i ++] = (uint32)(*s ++ * 30.5);
		} else {
			uint32 v = ((uint32)(* ++s) << 8);
			v |= * ++s;
			durations[i ++] = (uint32)(v * 30.5);
			++ s;

			durationsLength -= 2;
		}
#ifdef DEBUG
		printf(" %7d", durations[i - 1]);
		current ++;
		if (current == line) {
			current = 0;
			printf("\n\t\t");
		}
#endif
	}
#ifdef DEBUG
	EXELOG("\n");
#endif
    // =len(code)
	return durationsLength;
}

static int convert_durations_to_raw(uint32 *durations, uint32 dlen, uint8 *raw, uint32 rlen) {
	if (rlen < MAX_RAW_LENGTH) {
		return -1;
	}

	int i = 0;
	IRHeader *ph = (IRHeader *)raw;
	ph->frequency = 38;
	uint16 len = 0;
	for (i = 0; i < dlen; ++ i) {
		uint32 r = (durations[i] + 15) / 30.5; // + 15 to make it more accurate
		if (r > 0xffff) {
			EXELOG("Duration is too long: %d (%dth)", r, i);
			return -1;
		}
		uint16 v = (uint16)r;
		if (v <= 0xff) {
			if (len >= MAX_RAW_LENGTH - 4) {
				EXELOG("Too many durations");
			}
			ph->data[len ++] = (uint8)v;
		} else {
			if (len >= (MAX_RAW_LENGTH - 6)) {
				EXELOG("Too many durations");
				return -1;
			}
			ph->data[len ++] = 0;
			ph->data[len ++] = v >> 8;
			ph->data[len ++] = v & 0xff;
		}
	}
#if 0
	if (len % 4 != 0) {
		int padding = 4 - (len % 4);
		if (len + padding >= MAX_RAW_LENGTH - 4) {
			EXELOG("Too many durations");
			return -1;
		}
		for (i = 0; i < padding; ++ i) {
			ph->data[len ++] = 0;
		}
	}
#endif
	ph->length = len;

	return len + 4;
}

// 检查模型
static BOOL check_pattern(IR_PATTERN *pattern) {
	int i;
	for (i = 0; i < PATTERNSIZE; ++ i) {
		if (*(uint8 *)&pattern->part[i] == IREND) {
			break;
		}
	}
	return i == pattern->count;
}

static BOOL check_patterns(uint32 count, uint32 size, IR_PATTERN *patterns) {
	int i = 0;
	for (i = 0; i < size; ++ i) {
		IR_PATTERN *pattern = patterns + i;
		if (*(uint8 *)pattern == IREND) {
			break;
		}

		if (!check_pattern(pattern)) {
			return FALSE;
		}
	}

	return i == count;
}

// 检查是否匹配协议
static BOOL check_protocol(IR_PROTOCOL *ip) {
	int i;
	if (ip->size != sizeof(IR_PROTOCOL)) {
		EXELOG("<%s> *size* doesn't match!", ip->name);
		goto err;
	}

	if (ip->endian != BE_LF && ip->endian != BE_HF) {
		EXELOG("<%s> *endian* error!", ip->name);
		goto err;
	}

	if (!check_patterns(ip->paddingCount, IRPADDINGSIZE, ip->paddings)) {
		EXELOG("<%s> *paddings* error!", ip->name);
		goto err;
	}

	if (!check_patterns(ip->bitCount, IRBITSIZE, ip->bit)) {
		EXELOG("<%s> *bit* error!", ip->name);
		goto err;
	}

#ifdef IR_4_NORMAL
	if (!check_patterns(ip->toggleCount, IRTOGGLESIZE, ip->toggle)) {
		EXELOG("<%s> *toggle* error!", ip->name);
		goto err;
	}
#endif

	int bitCount = 0; // total bit count, it must under 64 since we use a 64 bit unsigned int to save the value.
	int bitCounts[CT_COUNT] = {0}; // all components' bitcount.
	int maxindex = -1; // the maximum index that components uses.
	int maxtype = -1; // the maximum used 'type' (CT_XXX - CT_DATA_BEGIN + 1).
	BOOL hasToggle = FALSE; // does this protocol has toggle component?
	int stopIndex = -1;
	for (i = 0; i < IRCOMPONENTSIZE; ++ i) {
		IR_COMPONENT *ic = ip->components + i;
		if (*(uint8 *)ic == IREND) {
			if (stopIndex != -1 && stopIndex != i - 1) {
				EXELOG("<%s> has stop component but it is not the LAST component!", ip->name);
				goto err;
			}
			break;
		}

		if (ic->bitCount == 0 && ic->index >= ip->paddingCount) {
			EXELOG("<%s> *component[%d]* beyond padding count limitation(%d)!", ip->name, i, ip->paddingCount);
			goto err;
		} else if (ic->bitCount == 0) {
			if ((int)ic->index > maxindex) {
				maxindex = ic->index;
			}
		}

		if (ic->bitCount == 1 && ic->type == CT_TOGGLE) {
#ifdef IR_4_NORMAL
			if (ip->toggleCount < 2) {
				EXELOG("<%s> has toggle component but doesn't have toggle patterns!", ip->name);
				goto err;
			}
			hasToggle = TRUE;
#endif
		} else if (ic->bitCount == 1 && ic->type == CT_STOP) {
			if ((int)ip->tf <= 0) {
				EXELOG("<%s> has stop component but its 'tf' has no value!", ip->name);
				goto err;
			}
			stopIndex = i;
		} else if (ic->bitCount > 0) {
			if (ic->type < CT_DATA_BEGIN || ic->type > CT_DATA_END) {
				EXELOG("<%s> component[%d] has wrong type!", ip->name, i);
				goto err;
			}
			bitCounts[ic->type - CT_DATA_BEGIN] = ic->bitCount;
			bitCount += ic->bitCount;
			if (maxtype < (int)(ic->type - CT_DATA_BEGIN)) {
				maxtype = (int)(ic->type - CT_DATA_BEGIN);
			}
		}
	}
	if (maxindex != ip->paddingCount - 1) {
		EXELOG("<%s> has %d paddings but it only uses %d!", ip->name, ip->paddingCount, maxindex);
		goto err;
	}
#ifdef IR_4_NORMAL
	if (!hasToggle && ip->toggleCount > 0) {
		EXELOG("<%s> doesn't have toggle component but has toggle patterns!", ip->name);
		goto err;
	}
	if (bitCount > 64) {
		EXELOG("<%s> *components* too many bits (%d), the limitation is %d!", ip->name, bitCount, 64);
		goto err;
	}
#endif
	if (i != ip->componentCount) {
		EXELOG("<%s> components *count* should be %d but it is %d!", ip->name, i, ip->componentCount);
		goto err;
	}

#ifdef IR_4_NORMAL
	for (i = 0; i < COUNTOF(ip->checkers); ++ i) {
		if ((int)ip->checkers[i] == IREND) {
			break;
		}
		if (ip->checkers[i] >= CC_COUNT) {
			EXELOG("<%s> *checker* error!", ip->name);
			goto err;
		}
		if (ip->checkers[i] != CC_DONTCHECK) {
			if (bitCounts[i * 2] != bitCounts[i * 2 + 1]) {
				EXELOG("<%s> checkers[%d] needs the according data have the same bit count", ip->name, i);
				goto err;
			}
		}
	}
	int needCheckers = (maxtype / 2) + 1;
	if (i != needCheckers) {
		EXELOG("<%s> needs %d checkers, but we have %d!", ip->name, needCheckers, i);
		goto err;
	}
#endif

	return TRUE;
err:
	return FALSE;
}

static BOOL end_with_high(IR_PROTOCOL *ip) {
	if (ip == nullptr) {
		return FALSE;
	}
	IR_PATTERN *pat = nullptr;
	IR_COMPONENT * ic = &ip->components[ip->componentCount - 1];
	if (ic->bitCount > 0) {
		pat = &ip->bit[0];
	} else {
		pat = &ip->paddings[ic->index];
	}

	return pat->part[pat->count - 1].type == LT_HIGH;
}

static BOOL end_with_stop(IR_PROTOCOL *ip) {
	if (ip == nullptr) {
		return FALSE;
	}
	IR_COMPONENT * ic = &ip->components[ip->componentCount - 1];
	return (ic->bitCount == 1 && ic->type == CT_STOP);
}

static void dbg_log(const char *msg, ...) {
#ifdef EXE
	char buf[BUFSIZE];
	buf[0] = 0;
	va_list args;
	va_start(args, msg);
	vsLUAT_DEBUG_PRINT(buf, msg, args);
	va_end(args);
	printf("%s\n", buf);
#endif
}

void no_log(const char *msg, ...) {}


BOOL ir_parse(IRData *irdata, uint8 *raw, uint32 length, void * irProtocol, uint32 protocolCount)
{
	if (length >= MAX_RAW_LENGTH) {
    	printf("length is %d\n", length);
		return FALSE;
	}
#ifndef IRCODE_PARSE_TEST
	if(irProtocol==NULL || protocolCount==0)
		return FALSE;
	sProtocols = (IR_PROTOCOL *)irProtocol;
	sProtocolCount = protocolCount;
#endif
	/*
        raw=code 38khz
        length=len(code)
        irdata = [("name", c_char * 32),
                  ("count", c_uint32),
                  ("data", c_uint32 * 64),
                  ("value", c_uint64),
                  ("toggle", c_bool),
                  ("repeat", c_int),
                  ("interval", c_int)]
        durations=[len(code)]{}
     */
    // convert_raw_to_durations:38khz红码转换成电频波形码 返回一个
	uint32 durations[MAX_RAW_LENGTH] = {0};
	int durataionsLength = convert_raw_to_durations(raw, length, durations);
	if (durataionsLength == -1) {
		return FALSE;
	}

	return ir_parse_durations(irdata, durations, durataionsLength,
						  irProtocol, protocolCount);
}


BOOL ir_parse_durations(IRData *irdata, uint32 *durations, uint32 length,
						void *irProtocol, uint32 protocolCount)
{
	if (irdata == NULL || durations == NULL || length == 0 ||
		length >= MAX_RAW_LENGTH || irProtocol == NULL || protocolCount == 0) {
		return FALSE;
	}

	sProtocols = (IR_PROTOCOL *)irProtocol;
	sProtocolCount = protocolCount;

	for (int i = 0; i < COUNTOF(parsers); ++ i) {
		if ((*parsers[i])(irdata, durations, length)) {
			return TRUE;
		}
	}
	return FALSE;
}


int convert_raw2durations(uint8 *raw, uint32 *durations, uint32 length) {

	return convert_raw_to_durations(raw, length, durations);
}

BOOL ir_compare_raw(uint8 *raw1, uint32 length1, uint8 *raw2, uint32 length2) {
    uint32 src[10240], dst[10240];
    int srclen = convert_raw2durations(raw1, src, length1);
    int dstlen = convert_raw2durations(raw2, dst, length2);

    if (srclen == -1 || dstlen == -1) {
        LOG("convert raw to duration failed %d : %d\n", srclen, dstlen);
        return FALSE;
    }

    int min = srclen > dstlen ? dstlen : srclen;
    for (int i = 0; i < min; ++ i) {
        uint32 s = src[i];
        uint32 d = dst[i];

        uint32 delta = abs((int)(s - d));
        uint32 max = s > d ? s : d;
        if (delta > max / 5) {
            if ((i == min - 1) && ((i & 1) == 1)) {
                continue; // the last even one is low so it dons't care.
            }
#ifdef DEBUG
			printf("%d(th) s = %d : d = %d\n", i, s, d);
            dumpduration(src, (size_t)srclen);
			printf("----------------------\n");
            dumpduration(dst, (size_t)dstlen);
#endif

            return FALSE;
        }
    }
    return TRUE;
}

static void dumpduration(uint32 *ds, size_t length) {
    int i = 0;
    for(;;) {
        printf("%8d ", ds[i ++]);
        if (i % 8 == 0) {
            printf("\n");
        }
        if (i == length) {
            printf("\n");
            break;
        }
    }
}

static IR_PROTOCOL* search_protocol(const char *name) {
	for (int i = 0; i < sProtocolCount; ++ i) {
		IR_PROTOCOL *pf = sProtocols + i;
		if (strcmp(pf->name, name) == 0) {
			return pf;
		}
	}
	return nullptr;
}


int ir_generate_duration(uint32 *durations, uint32 length, IR_PROTOCOL *ip, IRData *irdata, int32 times) {
	if (length < MAX_RAW_LENGTH) {
		//assert(FALSE && "Call ir_generate() with a too small buffer.");
		return -1;
	}

#ifdef IR_4_NORMAL
	uint64 irvalue = irdata->value;
#elif defined(IR_4_AC)
	//
#endif
	int i = 0;
	if (ip == nullptr) {
		//assert(FALSE && "Use an empty protocol.");
		return -1;
	}
	// EXELOG("Get protocol: %s", ip->name);

	// 2. generate the durations
	int maxbitlen = 0;
	for (i = 0; i < ip->bitCount; ++ i) {
		if (ip->bit[i].count > maxbitlen) {
			maxbitlen = ip->bit[i].count;
		}
	}
	int bitCount = 0;
	for (i = 0; i < ip->componentCount; ++ i) {
		IR_COMPONENT *ic = ip->components + i;
		if (ic->bitCount > 0 && ic->type >= CT_DATA_BEGIN && ic->type <= CT_DATA_END) {
			bitCount += ic->bitCount;
#ifdef IR_4_NORMAL
		} else if (ic->bitCount == 1 && ic->type == CT_TOGGLE) {
			bitCount += ip->toggle[0].count;
#endif
		} else {
			bitCount += ip->paddings[ic->index].count;
		}
	}
	int maxlen = bitCount * maxbitlen;
	if (maxlen >= length) {
		LOG("buffer for durations is too small: %d vs %d", maxlen, length);
		return -1;
	}
	uint32 *data = durations;

	IR_LEVEL_TYPE ilt = LT_HIGH;
	int count = 0;
	int j = 0;
	int width = WIDTHFROMBITS(ip->bitCount);
#ifdef IR_4_NORMAL
	uint64 value = irvalue;
#endif
	for (i = 0; i < ip->componentCount; ++ i) {
		IR_PATTERN *pat = nullptr;
		IR_COMPONENT *ic = &ip->components[i];
		if (ic->bitCount > 0 && ic->type >= CT_DATA_BEGIN && ic->type <= CT_DATA_END) {
			const int gap = 64 - ic->bitCount;
#ifdef IR_4_NORMAL
			uint64 v = value;
			v <<= gap;
			v >>= gap;
#elif defined(IR_4_AC)
			uint64 v = irdata->data[i];
#endif
			EXELOG("\tcomponent[%d]: value = 0x%llX, bitcount: %d, width: %d, gap: %d", i, v, ic->bitCount, width, gap);
			for (j = 0; j < ic->bitCount; j += width) {
				uint64 vv = v;
				if (ip->endian == BE_HF) {
					// EXELOG("<< %d", (gap + width * j));
					vv <<= (gap + j);
					// EXELOG(">> %d", (64 - width));
					vv >>= (64 - width);
				} else {
					vv <<= (64 - j - width);
					vv >>= (64 - width);
				}
				EXELOG("vv = 0x%llX, v = 0x%llX", vv, v);
				if (vv >= BITSFROMWIDTH(width)) {
					EXELOG("vv=0x%llX, width=%d", vv, width);
					//assert(FALSE && "ir_generate() with data error");
					goto err;
				}
				pat = ip->bit + vv;
				EXELOG("generated: %d - %d", j, vv);
				int k;
				for (k = 0; k < pat->count; ++ k) {
					if (ilt != pat->part[k].type) {
						if (count == 0) {
							EXELOG("Begin with a low level, it shouldn't happen");
							goto err;
						}
						data[count - 1] += pat->part[k].duration;
					} else {
						data[count ++] = pat->part[k].duration;
						FLIP_IR_LEVEL_TYPE(ilt);
					}
				}
			}
#ifdef IR_4_NORMAL
			value >>= ic->bitCount;
#endif
		} else {
			if (ic->bitCount == 1 && ic->type == CT_TOGGLE) {
#ifdef IR_4_NORMAL
				pat = ip->toggle + (times % 2);
#endif
			} else if (ic->bitCount == 1 && ic->type == CT_STOP) {
				uint32 t = 0;
				for (j = count - 1; j >= 0; -- j) {
					t += data[j];
				}
				if (count % 2 == 0) {
					data[count - 1] += ip->tf - t;
				} else {
					data[count] = ip->tf - t;
					count ++;
				}
				continue;
			} else {
				pat = ip->paddings + ic->index;
			}
			for (j = 0; j < pat->count; ++ j) {
				if (ilt != pat->part[j].type) {
					if (count == 0) {
						EXELOG("Begin with a low level, it shouldn't happen");
						goto err;
					}
					data[count - 1] += pat->part[j].duration;
				} else {
					data[count ++] = pat->part[j].duration;
					FLIP_IR_LEVEL_TYPE(ilt);
				}
			}
		}
	}

	data = nullptr;
	return count;

err:
	EXELOG("err!");
	data = nullptr;
	return -1;
}


static int sGenerateCount = 0;
int ir_generate(uint8 *raw, uint32 length, IRData *irdata, int32 times) {
	sGenerateCount = times == -1 ? (sGenerateCount + 1) : times;
	uint32 durations[BUFSIZE];

	IR_PROTOCOL *pf = search_protocol(irdata->name);
	IR_PROTOCOL *pf2 = pf;
	if (pf->repeatName[0] != 0) {
		pf2 = search_protocol(pf->repeatName);
		if (pf2 == nullptr) {
			pf2 = pf;
		}
	}

	int count = ir_generate_duration(durations, BUFSIZE, pf, irdata, sGenerateCount);
	if (count == -1) {
		return -1;
	}

	uint32 *p = durations + count;
	int repeat = irdata->repeat;
	while (repeat > 1) {
		if (irdata->interval > 0) {
			EXELOG("interval: %d\n", irdata->interval);
			*p ++ = irdata->interval;
		}
		count = ir_generate_duration(p, durations + BUFSIZE - p, pf2, irdata, sGenerateCount);
		if (count > 0) {
			p += count;
		} else {
			EXELOG("generate repeat failed!!\n");
		}
		-- repeat;
	}
	count = p - durations;

	if (convert_durations_to_raw(durations, count, raw, length) < 0) {
		EXELOG("convert durations to raw failed.");
		return -1;
	}

	// test the result
	IRData ir;
	if (!ir_parse(&ir, raw, ((IRHeader *)raw)->length + 4, sProtocols, sProtocolCount)) {
		EXELOG("\n------------------------------\n\ncan't convert back!");
		return -1;
	}
	if (ir.value != irdata->value) {
		EXELOG("\n------------------------------\n\ncan't convert to same value(%ld-%ld)!", ir.value, irdata->value);
		return -1;
	}
	if (strcmp(ir.name, irdata->name) != 0) {
		EXELOG("\n------------------------------\n\ncan't convert to same protocol(%s)!", ir.name);
		return -1;
	}
	if (ir.repeat != irdata->repeat) {
		EXELOG("\n------------------------------\n\ncan't convert to same repeat(%d - %d)!", ir.repeat, irdata->repeat);
		return -1;
	}

	EXELOG("\n\nRegenerate successfully!!\n\n");
	return ((IRHeader *)raw)->length + 4;
}

BOOL ir_load_protocols(void *buff, uint32 length) {
	if (IRCHECKERSIZE < ((CT_DATA_END - CT_DATA_BEGIN)/2 + 1)) {
		EXELOG("IRCHECKERSIZE is too small (%d vs %d)", IRCHECKERSIZE, (CT_DATA_END - CT_DATA_BEGIN + 1));
		return FALSE;
	}

	if (length % sizeof(IR_PROTOCOL) != 0) {
		return FALSE;
	}

	int count = length / sizeof(IR_PROTOCOL);
	if (count == 0) {
		return FALSE;
	}
	IR_PROTOCOL *_protocols = (IR_PROTOCOL *)buff;
	int i = 0;
	for (i = 0; i < count; ++ i) {
		if (!check_protocol(_protocols + i)){
			return FALSE;
		}
	}

	sProtocolCount = count;
	sProtocols = _protocols;

	return TRUE;
}


BOOL ir_init() {
	// printf("size: %lu\n", sizeof(protocols));
	// return FALSE;
	return ir_load_protocols(sProtocols, sizeof(IR_PROTOCOL)*sProtocolCount);
}

