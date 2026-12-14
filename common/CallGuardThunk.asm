; The call guard's thunk (CallGuard.h): a call out of this module made through one of the 128 stubs below comes here,
; with the slot's number in r10. The caller's nonvolatile registers (rbx, rbp, rsi, rdi, r12 to r15, xmm6 to xmm15) are
; kept aside, the slot's target is called with the caller's arguments (rcx, rdx, r8, r9, xmm0 to xmm3 untouched, and the
; first STACK_ARGS stack arguments copied), and after it returns every one of those registers is compared with what it
; was. A difference (which the Windows x64 calling convention never allows) is reported to F4MP_CallGuardReport, and
; every register is put back as it was whatever happened. The target's return value (rax, or xmm0) is handed back.
;
; r10 and r11 are volatile and carry no argument in the Windows x64 calling convention, so a stub may use r10.
; Windows x64 only (ml64).

OPTION CASEMAP:NONE

N_SLOTS        EQU 128
STACK_ARGS     EQU 12           ; the 5th to the 16th argument (no guarded function takes more)

; The frame below the eight pushes, from rsp after the prologue:
ARGS_AT        EQU 20h          ; the callee's home space is 00h-1Fh; the copied stack arguments follow it
SLOT_AT        EQU 80h          ; ARGS_AT + STACK_ARGS * 8
RESULT_AT      EQU 88h
BEFORE_AT      EQU 90h          ; rbx, rbp, rsi, rdi, r12, r13, r14, r15 before the call (a second copy of the pushes)
AFTER_AT       EQU 0D0h         ; the same after it
XMM_AT         EQU 110h         ; xmm6 to xmm15 (16-byte aligned: rsp is, after the prologue)
FRAME_SIZE     EQU 1B8h         ; >= XMM_AT + 0A0h, and 8 mod 16 so that rsp is 16-aligned at the call
PUSHED_AT      EQU FRAME_SIZE        ; r15, r14, r13, r12, rdi, rsi, rbx, rbp, 8 bytes each from here
CALLER_ARGS_AT EQU FRAME_SIZE + 40h + 28h  ; past the pushes and the return address: the caller's home space, then its 5th argument

EXTERN F4MP_CallGuardTargets:QWORD
EXTERN F4MP_CallGuardReport:PROC

.code

F4MP_CallGuardCommon PROC FRAME
	push rbp
	.pushreg rbp
	push rbx
	.pushreg rbx
	push rsi
	.pushreg rsi
	push rdi
	.pushreg rdi
	push r12
	.pushreg r12
	push r13
	.pushreg r13
	push r14
	.pushreg r14
	push r15
	.pushreg r15
	sub rsp, FRAME_SIZE
	.allocstack FRAME_SIZE
	movaps xmmword ptr [rsp + XMM_AT + 000h], xmm6
	.savexmm128 xmm6, XMM_AT + 000h
	movaps xmmword ptr [rsp + XMM_AT + 010h], xmm7
	.savexmm128 xmm7, XMM_AT + 010h
	movaps xmmword ptr [rsp + XMM_AT + 020h], xmm8
	.savexmm128 xmm8, XMM_AT + 020h
	movaps xmmword ptr [rsp + XMM_AT + 030h], xmm9
	.savexmm128 xmm9, XMM_AT + 030h
	movaps xmmword ptr [rsp + XMM_AT + 040h], xmm10
	.savexmm128 xmm10, XMM_AT + 040h
	movaps xmmword ptr [rsp + XMM_AT + 050h], xmm11
	.savexmm128 xmm11, XMM_AT + 050h
	movaps xmmword ptr [rsp + XMM_AT + 060h], xmm12
	.savexmm128 xmm12, XMM_AT + 060h
	movaps xmmword ptr [rsp + XMM_AT + 070h], xmm13
	.savexmm128 xmm13, XMM_AT + 070h
	movaps xmmword ptr [rsp + XMM_AT + 080h], xmm14
	.savexmm128 xmm14, XMM_AT + 080h
	movaps xmmword ptr [rsp + XMM_AT + 090h], xmm15
	.savexmm128 xmm15, XMM_AT + 090h
	.endprolog

	mov qword ptr [rsp + SLOT_AT], r10
	mov qword ptr [rsp + BEFORE_AT + 00h], rbx
	mov qword ptr [rsp + BEFORE_AT + 08h], rbp
	mov qword ptr [rsp + BEFORE_AT + 10h], rsi
	mov qword ptr [rsp + BEFORE_AT + 18h], rdi
	mov qword ptr [rsp + BEFORE_AT + 20h], r12
	mov qword ptr [rsp + BEFORE_AT + 28h], r13
	mov qword ptr [rsp + BEFORE_AT + 30h], r14
	mov qword ptr [rsp + BEFORE_AT + 38h], r15

	; The caller's stack arguments, where the callee looks for them (reading past the ones it passed only reads the
	; caller's own frame).
	n = 0
	REPT STACK_ARGS
		mov rax, qword ptr [rsp + CALLER_ARGS_AT + n * 8]
		mov qword ptr [rsp + ARGS_AT + n * 8], rax
		n = n + 1
	ENDM

	lea rax, F4MP_CallGuardTargets
	mov rax, qword ptr [rax + r10 * 8]
	call rax

	mov qword ptr [rsp + RESULT_AT], rax
	mov qword ptr [rsp + AFTER_AT + 00h], rbx
	mov qword ptr [rsp + AFTER_AT + 08h], rbp
	mov qword ptr [rsp + AFTER_AT + 10h], rsi
	mov qword ptr [rsp + AFTER_AT + 18h], rdi
	mov qword ptr [rsp + AFTER_AT + 20h], r12
	mov qword ptr [rsp + AFTER_AT + 28h], r13
	mov qword ptr [rsp + AFTER_AT + 30h], r14
	mov qword ptr [rsp + AFTER_AT + 38h], r15

	; r11d: the mask (CallGuard.h). Only volatile registers are used from here; xmm0 (a float result) is left alone.
	xor r11d, r11d
	n = 0
	REPT 8
		mov rcx, qword ptr [rsp + AFTER_AT + n * 8]
		cmp rcx, qword ptr [rsp + BEFORE_AT + n * 8]
		je @F
		bts r11d, n
	@@:
		n = n + 1
	ENDM
	n = 0
	FOR reg, <xmm6, xmm7, xmm8, xmm9, xmm10, xmm11, xmm12, xmm13, xmm14, xmm15>
		movaps xmm5, xmmword ptr [rsp + XMM_AT + n * 10h]
		pcmpeqb xmm5, reg
		pmovmskb ecx, xmm5
		cmp ecx, 0FFFFh
		je @F
		bts r11d, 8 + n
	@@:
		n = n + 1
	ENDM
	; The pushed copies against the second copy: the stack under the caller written over during the call.
	n = 0
	FOR off, <30h, 38h, 28h, 20h, 18h, 10h, 08h, 00h>
		mov rcx, qword ptr [rsp + PUSHED_AT + off]
		cmp rcx, qword ptr [rsp + BEFORE_AT + n * 8]
		je @F
		bts r11d, 24 + n
	@@:
		n = n + 1
	ENDM

	test r11d, r11d
	jz restore
	mov rcx, qword ptr [rsp + SLOT_AT]
	mov edx, r11d
	lea r8, [rsp + BEFORE_AT]
	lea r9, [rsp + AFTER_AT]
	; The report is C++ and may use xmm0, which holds a float result: kept in the copied arguments' room (free now, and
	; 16-aligned) across it.
	movaps xmmword ptr [rsp + ARGS_AT], xmm0
	call F4MP_CallGuardReport
	movaps xmm0, xmmword ptr [rsp + ARGS_AT]

restore:
	movaps xmm6, xmmword ptr [rsp + XMM_AT + 000h]
	movaps xmm7, xmmword ptr [rsp + XMM_AT + 010h]
	movaps xmm8, xmmword ptr [rsp + XMM_AT + 020h]
	movaps xmm9, xmmword ptr [rsp + XMM_AT + 030h]
	movaps xmm10, xmmword ptr [rsp + XMM_AT + 040h]
	movaps xmm11, xmmword ptr [rsp + XMM_AT + 050h]
	movaps xmm12, xmmword ptr [rsp + XMM_AT + 060h]
	movaps xmm13, xmmword ptr [rsp + XMM_AT + 070h]
	movaps xmm14, xmmword ptr [rsp + XMM_AT + 080h]
	movaps xmm15, xmmword ptr [rsp + XMM_AT + 090h]
	mov rax, qword ptr [rsp + RESULT_AT]
	add rsp, FRAME_SIZE
	pop r15
	pop r14
	pop r13
	pop r12
	pop rdi
	pop rsi
	pop rbx
	pop rbp
	ret
F4MP_CallGuardCommon ENDP

; The stubs: slot n's is the 16 bytes at F4MP_CallGuardStubs + n * 16, `mov r10d, n` (41 BA n) then a jump to the thunk.
; CallGuard.cpp checks every stub's first six bytes before it uses any. Leaf code that never moves rsp: no unwind data
; needed.
ALIGN 16
PUBLIC F4MP_CallGuardStubs
F4MP_CallGuardStubs LABEL BYTE
n = 0
REPT N_SLOTS
	ALIGN 16
	mov r10d, n
	jmp F4MP_CallGuardCommon
	n = n + 1
ENDM

END
