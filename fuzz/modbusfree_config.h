/* Configuration for the fuzz target: every transport and function, the
 * largest Report Slave ID buffer, and assertions on (a reachable assertion
 * is a crash on a device). */
#ifndef MODBUSFREE_CONFIG_H
#define MODBUSFREE_CONFIG_H
#define MB_RTU_ENABLED 1
#define MB_ASCII_ENABLED 1
#define MB_TCP_ENABLED 1
#define MB_ASCII_TIMEOUT_SEC 1
/* -DMB_SER_BUFFERED_IO=1 builds the buffered variant of the target. */
#ifndef MB_SER_BUFFERED_IO
#define MB_SER_BUFFERED_IO 0
#endif
#define MB_RTU_TX_COMPLETE_EMPTY 0
#define MB_FUNC_HANDLERS_MAX 16
#define MB_FUNC_OTHER_REP_SLAVEID_BUF 251
#define MB_FUNC_READ_COILS_ENABLED 1
#define MB_FUNC_READ_DISCRETE_INPUTS_ENABLED 1
#define MB_FUNC_READ_HOLDING_ENABLED 1
#define MB_FUNC_READ_INPUT_ENABLED 1
#define MB_FUNC_WRITE_COIL_ENABLED 1
#define MB_FUNC_WRITE_HOLDING_ENABLED 1
#define MB_FUNC_WRITE_MULTIPLE_COILS_ENABLED 1
#define MB_FUNC_WRITE_MULTIPLE_HOLDING_ENABLED 1
#define MB_FUNC_OTHER_REP_SLAVEID_ENABLED 1
#define MB_FUNC_READ_FILE_ENABLED 1
#define MB_FUNC_WRITE_FILE_ENABLED 1
#define MB_FUNC_READWRITE_HOLDING_ENABLED 1
#define MB_ASSERT_ENABLED 1
#define MB_STATS_ENABLED 1
#endif
