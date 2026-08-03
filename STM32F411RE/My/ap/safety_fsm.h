#ifndef __AP_SAFETY_FSM_H__
#define __AP_SAFETY_FSM_H__

#include "hw.h"

/* =============================================================================
 *  안전 상태 머신
 *
 *  Pi 가 100ms 주기로 보내는 비전 판정(packet.c) 과 통신 상태를 보고
 *  릴레이 2채널 / 서보 / LED / 부저를 결정한다.
 *
 *  열거값 순서는 텔레메트리로 그대로 나가므로 host 의 fsm_name[] 과
 *  **반드시 일치**해야 한다 (server.c, stm_client.c).
 *      { "INIT","NORMAL","CAUTION","LEAK","DANGER","COMM_WARN","COMM_TRIP" }
 * ========================================================================== */
typedef enum {
    FSM_INIT = 0,       /* 첫 유효 패킷 이전. 전부 차단 상태            */
    FSM_NORMAL,         /* 정상 운전                    (Jetson NORMAL)     */
    FSM_CAUTION,        /* 미량 누출. 경고만            (Jetson SMALL_LEAK) */
    FSM_LEAK,           /* 누출 확정. 펌프 차단 + 와이퍼 (Jetson WARNING)   */
    FSM_DANGER,         /* 단자 침범/대량. 전부 차단. 5s 유지 시 래치        */
    FSM_COMM_WARN,      /* 통신 경고. 펌프 차단 + 와이퍼 정지            */
    FSM_COMM_TRIP,      /* 통신 두절. 전부 차단 + 래치                  */
    FSM_MAX
} fsm_state_t;

/* --------------------------- 판정 임계값 ---------------------------------
 * AREA 는 0.01% 단위다 (500 = 5.00%). 기준 면적은 Monitoring ROI 다.
 *
 * 값은 Jetson 의 판정 기준(`UNet-main/Jetson Nano/config.yaml` 의 analysis 절)
 * 과 **같은 값**으로 맞춰져 있다. Jetson 이 DANGER 를 띄우면 STM32 도 DANGER 가
 * 되어야 하기 때문이다. 한쪽만 바꾸면 두 화면이 다른 단계를 표시한다.
 *
 *      config.yaml                  safety_fsm.h            단계
 *      leak_detect_ratio : 0.3 %  = FSM_AREA_CAUTION 30   SMALL_LEAK / CAUTION
 *      warning_ratio     : 1.5 %  = FSM_AREA_LEAK   150   WARNING    / LEAK
 *      danger_ratio      : 3.5 %  = FSM_AREA_DANGER 350   DANGER     / DANGER
 *
 * 값을 바꿀 일이 있으면 여기만 고친다. 판정 코드에는 상수를 직접 쓰지 않는다.
 * ----------------------------------------------------------------------- */
#define FSM_AREA_CAUTION        30      /* 0.30% 이상 : 주의            */
#define FSM_AREA_LEAK           150     /* 1.50% 이상 : 누출 확정       */
#define FSM_AREA_DANGER         350     /* 3.50% 이상 : 위험            */

/* SPREAD 는 면적 증분이 아니라 Jetson analyzer 가 확정한 확산 플래그(0/1) 다.
   Jetson 의 spreading_escalates 와 동일하게 한 단계 승격에만 쓴다. */
#define FSM_SPREAD_ESCALATE     1       /* spread != 0 : 한 단계 승격   */

/* --------------------------- 확정 프레임 수 ------------------------------
 * 100ms 슬롯 기준. 올릴 때는 즉시, 내릴 때만 약간 늦게 (히스테리시스).
 *
 * 왜 승격을 즉시로 두는가 :
 *   Jetson 이 이미 한 번 걸러낸 값을 보내온다(config.yaml 의 ema_alpha 0.25,
 *   detection_window_frames 3 / detection_required_frames 2, 그리고 확산은
 *   spreading_confirm_frames 5). 여기서 또 2프레임을 요구하면 이중 디바운스가
 *   되어 STM32 표시가 Jetson 화면보다 늘 한 박자 늦는다.
 *
 * 왜 완화만 3프레임을 남기는가 :
 *   여전히 비대칭이어야 한다. 잘못 올리면 잠깐 멈추는 것으로 끝나지만,
 *   잘못 내리면 누출 중에 펌프가 다시 돈다. 특히 면적이 임계값 경계
 *   (예 1.49% / 1.51%)를 오갈 때 완화까지 즉시로 두면 릴레이가 100ms 단위로
 *   붙었다 떨어졌다 하며 코일과 펌프 모터를 갉아먹는다. 300ms 는 그 채터링만
 *   막고 Jetson 과의 표시 차이는 사실상 없앤 값이다.
 * ----------------------------------------------------------------------- */
#define FSM_CONFIRM_UP          1u      /* 즉시   : CAUTION/LEAK 승격   */
#define FSM_CONFIRM_DANGER      1u      /* 즉시   : DANGER 차단은 지연 없음 */
#define FSM_CONFIRM_DOWN        3u      /* 300ms : 완화(복귀)           */
#define FSM_SENSOR_ERR_LEAK_CNT 30u     /* 3s 연속 센서오류 -> 누출 취급 */

/* --------------------------- 래치 확정 시간 ------------------------------
 * DANGER 진입 시 **차단은 즉시**(FSM_CONFIRM_DANGER=1) 하되, 사람이 B1 을
 * 눌러야만 풀리는 **래치는 DANGER 가 이만큼 연속 유지될 때만** 건다.
 *
 * 왜 차단과 래치를 분리하는가 :
 *   웹캠 앞을 손이 스치면 Jetson 이 danger_overlap(단 1프레임, 20픽셀)으로
 *   즉시 DANGER 를 올린다. 예전처럼 진입 즉시 래치하면 그때마다 사람이
 *   보드까지 가서 B1 을 눌러야 하고, 그게 반복되면 결국 래치를 꺼두게 된다 —
 *   그러면 진짜 사고에도 안 걸린다. 차단은 그대로 즉시 하므로 안전 여유는
 *   조금도 줄지 않는다. 스친 손은 0.2s 차단됐다가 스스로 복귀하고,
 *   진짜 위험은 5s 뒤 래치되어 사람 확인을 요구한다.
 *
 * 왜 COMM_TRIP 은 여전히 즉시 래치인가 :
 *   COMM_TRIP 은 FSM_COMM_TRIP_MS(1.5s) 두절을 이미 확인한 뒤에 들어오는
 *   상태라 그 자체가 시간 확정된 판정이다. 여기에 5s 를 또 얹을 이유가 없다.
 *
 * 연속을 요구하므로 DANGER 와 LEAK 을 오가며 깜빡이면 래치는 걸리지 않는다.
 * 그래도 도크 릴레이는 CAUTION/NORMAL 로 완화되기 전까지 끊긴 채로 있으므로
 * (fsmEnter 에서 DANGER/LEAK 모두 도크를 다시 붙이지 않는다) 위험하지 않다.
 * ----------------------------------------------------------------------- */
#define FSM_LATCH_CONFIRM       50u     /* 5s (100ms 슬롯 x 50) 연속 DANGER */

/* --------------------------- 와이퍼 확정 시간 ----------------------------
 * LEAK 진입 즉시 닦지 않고, LEAK 이 이만큼 **연속 유지될 때** 딱 한 번
 * 닦는다(HW_SERVO_WIPE_MAX_CYCLES 왕복 후 스스로 PARK 정지).
 *
 * 왜 즉시 닦지 않는가 :
 *   추론 결과는 LEAK 과 CAUTION 사이를 오갈 수 있다. 진입 즉시 닦으면
 *   경계에서 깜빡일 때마다 와이퍼가 기동해 SG90 이 계속 돌아간다.
 *   DANGER 의 래치를 FSM_LATCH_CONFIRM 으로 미루는 것과 같은 이유이며,
 *   차단(펌프 릴레이)은 그와 무관하게 LEAK 진입 즉시 그대로 한다 —
 *   늦추는 것은 청소일 뿐 안전 동작이 아니다.
 *
 * 왜 한 번만인가 :
 *   목적은 고인 액을 걷어내는 것이지 계속 문지르는 것이 아니다. 다시 닦으려면
 *   **NORMAL/CAUTION 까지 완화됐다가** 다시 LEAK 으로 올라와 이 시간을 새로
 *   채워야 한다. DANGER 나 COMM_* 로 튀었다 LEAK 으로 되돌아오는 것은 새 누출이
 *   아니라 같은 누출이므로 다시 닦지 않는다 — 오검출로 DANGER 를 한 번 찍고
 *   내려올 때마다 와이퍼가 또 도는 것을 막는다.
 * ----------------------------------------------------------------------- */
#define FSM_WIPE_CONFIRM        50u     /* 5s (100ms 슬롯 x 50) 연속 LEAK   */

/* --------------------------- 통신 타임아웃 ------------------------------ */
#define FSM_COMM_WARN_MS        500u    /* 5프레임 유실 : 경고          */
#define FSM_COMM_TRIP_MS        1500u   /* 15프레임 유실 : 차단 + 래치  */

void        safetyFsmInit(void);

/* 100ms 슬롯에서 호출한다. 판정 -> 출력 -> 텔레메트리 송신까지 한다. */
void        safetyFsmUpdate(void);

fsm_state_t safetyFsmGetState(void);
uint8_t     safetyFsmGetFlags(void);    /* PKT_FLAG_* 비트 조합 */
bool        safetyFsmIsLatched(void);
const char *safetyFsmGetName(fsm_state_t s);

#endif /* __AP_SAFETY_FSM_H__ */
