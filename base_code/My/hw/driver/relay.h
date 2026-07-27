#ifndef __HW_DRIVER_RELAY_H__
#define __HW_DRIVER_RELAY_H__

#include "hw_def.h"

bool    relayInit(void);            /* 전원 인가 직후 두 채널 모두 안전측(차단) */
void    relayEnable(uint8_t ch);    /* 통전 허용 (코일 여자 -> NO 접점 닫힘)    */
void    relayCut(uint8_t ch);       /* 차단     (코일 소자 -> NO 접점 열림)     */
void    relayCutAll(void);          /* 두 채널 동시 차단. Fail-safe 경로 전용   */
bool    relayIsEnabled(uint8_t ch);

#endif /* __HW_DRIVER_RELAY_H__ */
