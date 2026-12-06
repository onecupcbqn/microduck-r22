/* Unsigned ARM EABI division for Thumb-1. The quotient is returned in r0
 * and the remainder in r1, so both unsigned entry points share this code.
 * Shift until the divisor spans the dividend, then subtract one bit at a time.
 * All application divisors must be nonzero; UDF routes a bad divisor to fault(). */
.syntax unified
.cpu cortex-m0plus
.thumb
.section .text.body_udiv,"ax",%progbits
.global __aeabi_uidivmod, __aeabi_uidiv
.type __aeabi_uidivmod,%function
.thumb_func
__aeabi_uidivmod:
    cmp r1, #0
    beq .Linvalid
    movs r2, #0
    movs r3, #1
.Lalign:
    cmp r1, r0
    bhs .Ldivide
    cmp r1, #0
    bmi .Ldivide
    lsls r1, r1, #1
    lsls r3, r3, #1
    b .Lalign
.Ldivide:
    cmp r0, r1
    blo .Lnext
    subs r0, r0, r1
    orrs r2, r3
.Lnext:
    lsrs r1, r1, #1
    lsrs r3, r3, #1
    bne .Ldivide
    mov r1, r0
    mov r0, r2
    bx lr
.Linvalid:
    udf #0
.size __aeabi_uidivmod, .-__aeabi_uidivmod
.thumb_set __aeabi_uidiv,__aeabi_uidivmod
