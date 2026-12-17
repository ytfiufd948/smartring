; FreeRTOS V9.0.0 Cortex-M3 port assembly (from RVDS/ARM_CM3 port.c).
; Kept in a standalone ARMASM file because ARMCC 5.05 embedded __asm
; functions crashed on this build machine; armasm.exe assembles normally.

    AREA |.text|, CODE, READONLY
    THUMB
    PRESERVE8

    EXPORT SVC_Handler
    EXPORT PendSV_Handler
    EXPORT prvStartFirstTask
    EXPORT vPortGetIPSR

    IMPORT pxCurrentTCB
    IMPORT vTaskSwitchContext

;-----------------------------------------------------------
; void vPortSVCHandler( void )  (mapped to SVC_Handler)
;-----------------------------------------------------------
SVC_Handler
    ldr r3, =pxCurrentTCB
    ldr r1, [r3]
    ldr r0, [r1]
    ldmia r0!, {r4-r11}
    msr psp, r0
    isb
    mov r0, #0
    msr basepri, r0
    orr r14, r14, #0x0d
    bx r14
    ALIGN

;-----------------------------------------------------------
; static void prvStartFirstTask( void )
;-----------------------------------------------------------
prvStartFirstTask
    ldr r0, =0xE000ED08
    ldr r0, [r0]
    ldr r0, [r0]
    msr msp, r0
    cpsie i
    cpsie f
    dsb
    isb
    svc 0
    nop
    nop
    ALIGN

;-----------------------------------------------------------
; void xPortPendSVHandler( void )  (mapped to PendSV_Handler)
;-----------------------------------------------------------
PendSV_Handler
    mrs r0, psp
    isb
    ldr r3, =pxCurrentTCB
    ldr r2, [r3]
    stmdb r0!, {r4-r11}
    str r0, [r2]
    stmdb sp!, {r3, r14}
    mov r0, #191                ; configMAX_SYSCALL_INTERRUPT_PRIORITY
    msr basepri, r0
    dsb
    isb
    bl vTaskSwitchContext
    mov r0, #0
    msr basepri, r0
    ldmia sp!, {r3, r14}
    ldr r1, [r3]
    ldr r0, [r1]
    ldmia r0!, {r4-r11}
    msr psp, r0
    isb
    bx r14
    nop
    ALIGN

;-----------------------------------------------------------
; uint32_t vPortGetIPSR( void )
;-----------------------------------------------------------
vPortGetIPSR
    mrs r0, ipsr
    bx lr
    ALIGN

    END