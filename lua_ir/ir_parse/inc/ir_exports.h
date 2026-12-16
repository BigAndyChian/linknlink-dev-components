#ifndef IR_EXPORTS_H
#define IR_EXPORTS_H

#ifndef uint8
typedef unsigned char                          uint8;
#endif
#ifndef int8
typedef signed char                            int8;
#endif
#ifndef uint16
typedef unsigned short                         uint16;
#endif
#ifndef uint32
typedef unsigned int                           uint32;
#endif
#ifndef int32
typedef signed int                             int32;
#endif
#ifndef uint64
typedef unsigned long long                     uint64;
#endif

#if !defined(__cplusplus) && (!defined(__STDC_VERSION__) || __STDC_VERSION__ < 202311L) && !defined(nullptr)
#define nullptr                                NULL
#endif

#ifndef BOOL
#define BOOL                                   int
#endif

#ifndef TRUE
#define TRUE                                   1
#endif

#ifndef FALSE
#define FALSE                                  0
#endif

#ifndef COUNTOF
#define COUNTOF(x)                             (sizeof(x)/sizeof((x)[0]))
#endif

#define IRCOMPONENTSIZE                30


#define IR_4_AC

#ifdef IR_4_NORMAL
// the parsed data.
typedef struct _IRData {
	const char                                *name;
	uint64                                     value;
	BOOL                                       toggle;
	int        	                               repeat;
	int                                        interval; // used for repeating, in us
} IRData;

#elif defined(IR_4_AC)

typedef struct _IRData {
	char                                 name[32];
	uint32                                     count;
	uint32                                     data[IRCOMPONENTSIZE];
	// not used
	uint64                                     value;
	BOOL                                       toggle;
	int        	                               repeat;
	int                                        interval; // used for repeating, in us
} IRData;


#else
#endif

//#define MAX_RAW_LENGTH                         1200

#ifdef __cplusplus
extern "C" BOOL ir_parse(IRData *irdata, uint8 *raw, uint32 length);
extern "C" int ir_generate(uint8 *raw, uint32 length, IRData *irdata, int32 count);
extern "C" BOOL ir_load_protocols(void *buff, uint32 length);
extern "C" BOOL ir_init();
extern "C" int convert_raw2durations(uint8 *raw, uint32 *durations, uint32 length);

extern "C" BOOL ir_compare_raw(uint8 *origin, uint32 originlen, uint8 *reconstruct, uint32 reconstructlen);

extern "C" char* level2byte(int *level);
extern "C" char* byte2level(char *protocol, char *value_in_hex, int repeat, int interval, int sn);
#else
BOOL ir_parse(IRData *irdata, uint8 *raw, uint32 length, void * irProtocol, uint32 protocolCount);
BOOL ir_parse_durations(IRData *irdata, uint32 *durations, uint32 length,
						void *irProtocol, uint32 protocolCount);
extern int ir_generate(uint8 *raw, uint32 length, IRData *irdata, int32 count);
extern BOOL ir_load_protocols(void *buff, uint32 length);
extern int convert_raw2durations(uint8 *raw, uint32 *durations, uint32 length);
extern BOOL ir_compare_raw(uint8 *origin, uint32 originlen, uint8 *reconstruct, uint32 reconstructlen);


extern char* level2byte(int *level);
extern char* byte2level(char *protocol, char *value_in_hex, int repeat, int interval, int sn);

#endif

#endif
