#ifndef IR_TYPES_H
#define IR_TYPES_H
#include "ir_exports.h"

// DISABLE PROTOCOLS...
#define DISABLE_AD6200_HY
#define DISABLE_UNKNOWN_40BIT
// DISABLE PROTOCOLS...

#ifndef IREND
#define IREND                           0xff
#endif

/*
 * The protocol table is serialized by the cloud tool with a one-byte endian
 * field.  Keeping this as a C enum makes it four bytes with the ESP toolchain
 * and shifts every field that follows it, so the downloaded table can never
 * be parsed correctly.
 */
typedef uint8 IR_BIT_ENDIAN;
enum {
	BE_HF, // High bit first
	BE_LF  // Low bit first
};

typedef enum _IR_LEVEL_TYPE {
	LT_HIGH,
	LT_LOW
} IR_LEVEL_TYPE;

typedef struct _IR_LEVEL {
	IR_LEVEL_TYPE                  type;
	uint32                         duration;  // in us
	uint32                         tolerance; // in us
} IR_LEVEL;

#define PATTERNSIZE                    8//16
typedef struct _IR_PATTERN {
	uint32                         count;
	IR_LEVEL                       part[PATTERNSIZE];
} IR_PATTERN;

#ifdef IR_4_NORMAL

	typedef enum _IR_COMPONENT_TYPE {
		CT_NONE,
		CT_TOGGLE,
		CT_DATA_BEGIN,
		CT_CUSTOM1 = CT_DATA_BEGIN, // Custom code
		CT_CUSTOM2,
		CT_CTL1, // Control code
		CT_CTL2,
		CT_DATA1, // Data code
		CT_DATA2,
		CT_SYS1, // System code
		CT_SYS2,
		CT_CMD1, // Command code
		CT_CMD2,
		CT_EXT1, // Extend code
		CT_EXT2,
		CT_PT1, // Product code
		CT_PT2,
		CT_DATA_END = CT_PT2,
		CT_STOP,
		CT_COUNT
	} IR_COMPONENT_TYPE;

#elif defined(IR_4_AC)

	typedef enum _IR_COMPONENT_TYPE {
		CT_NONE,
		CT_TOGGLE,
		CT_DATA_BEGIN,
		CT_DATA = CT_DATA_BEGIN,
		CT_DATA_END = CT_DATA,
		CT_STOP,
		CT_COUNT
	} IR_COMPONENT_TYPE;


#endif

typedef enum _IR_CODE_CHECKER {
	CC_DONTCHECK,
	CC_EQUAL,
	CC_COMPLEMENT,
	CC_COUNT
} IR_CODE_CHECKER;

#define IRCOMPONENTBITSIZE             32
typedef struct _IR_COMPONENT {
	uint32                         bitCount; // must under IRCOMPONENTBITSIZE, 0 means this component is a padding
	union {
	        uint32                 index;
	        IR_COMPONENT_TYPE      type;
	};
} IR_COMPONENT;

#define IRPROTOCOLNAMELENGTH           24//32
#define IRCHECKERSIZE                  ((CT_DATA_END-CT_DATA_BEGIN)/2 + 1)//20//32
#define IRPADDINGSIZE                  8//20
#ifndef NO16BITS
#define IRBITSIZE                      4//20
#else
#define IRBITSIZE                      9//20
#endif
#define IRTOGGLESIZE                   4//8
#define REPEATSIZE                     2//8

#ifdef IR_4_NORMAL

typedef struct _IR_PROTOCOL {
	uint32                         size; // structure size, used for versioning

	const char                     name[IRPROTOCOLNAMELENGTH];
	const char                     repeatName[IRPROTOCOLNAMELENGTH+1];
	IR_BIT_ENDIAN                  endian;
	uint32                         tf; // length of one frame
	IR_CODE_CHECKER                checkers[IRCHECKERSIZE];
	
	uint32                         paddingCount;
	IR_PATTERN                     paddings[IRPADDINGSIZE];
	
	uint32                         bitCount;
	IR_PATTERN                     bit[IRBITSIZE];

	uint32                         toggleCount;
	IR_PATTERN                     toggle[IRTOGGLESIZE];

	uint32                         componentCount;
	IR_COMPONENT                   components[IRCOMPONENTSIZE];
} IR_PROTOCOL;

#elif defined(IR_4_AC)

typedef struct _IR_PROTOCOL {
	uint32                         size; // structure size, used for versioning

	const char                     name[IRPROTOCOLNAMELENGTH];
	const char                     repeatName[IRPROTOCOLNAMELENGTH+1];
	IR_BIT_ENDIAN                  endian;
	uint32                         tf; // length of one frame
	
	uint32                         paddingCount;
	IR_PATTERN                     paddings[IRPADDINGSIZE];
	
	uint32                         bitCount;
	IR_PATTERN                     bit[IRBITSIZE];

	uint32                         componentCount;
	IR_COMPONENT                   components[IRCOMPONENTSIZE];
} IR_PROTOCOL;

#else

#endif

#endif
