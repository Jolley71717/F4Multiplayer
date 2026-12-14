; Helpers for CallGuardTests.cpp: a function that breaks the Windows x64 calling convention on purpose, and a caller that
; puts known values in every nonvolatile register, makes a call, and says which of them came back changed (with the
; call guard's mask bits: rbx, rbp, rsi, rdi, r12, r13, r14, r15 as bits 0 to 7, xmm6 to xmm15 as bits 8 to 17).

OPTION CASEMAP:NONE

.const
ALIGN 16
pattern BYTE 16 DUP (0A5h)

.code

; uint64_t F4MP_TestClobber(uint64_t a_which): 0 zeroes r13, 1 rbx, 2 xmm7, anything else r12 and r15; none is put
; back. Returns a_which + 1. Leaf code that never moves rsp.
F4MP_TestClobber PROC
	cmp rcx, 0
	jne @F
	xor r13d, r13d
	jmp done
@@:
	cmp rcx, 1
	jne @F
	xor ebx, ebx
	jmp done
@@:
	cmp rcx, 2
	jne @F
	xorps xmm7, xmm7
	jmp done
@@:
	xor r12d, r12d
	xor r15d, r15d
done:
	lea rax, [rcx + 1]
	ret
F4MP_TestClobber ENDP

; double F4MP_TestClobberDouble(double a_value): puts a fixed junk value in r13 (not put back: whatever the caller kept
; there, this changes it) and returns a_value * 2, in xmm0. Leaf code that never moves rsp.
F4MP_TestClobberDouble PROC
	mov r13, 0BADC0DE5A5A5A5A5h
	addsd xmm0, xmm0
	ret
F4MP_TestClobberDouble ENDP

; uint64_t F4MP_TestCallChecked(void* a_function, uint64_t a_argument): calls a_function(a_argument) with known values in
; every nonvolatile register; returns the mask of those that came back changed (0: none). Its own caller's registers
; are put back as they were.
F4MP_TestCallChecked PROC FRAME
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
	sub rsp, 0C8h
	.allocstack 0C8h
	movaps xmmword ptr [rsp + 020h], xmm6
	.savexmm128 xmm6, 020h
	movaps xmmword ptr [rsp + 030h], xmm7
	.savexmm128 xmm7, 030h
	movaps xmmword ptr [rsp + 040h], xmm8
	.savexmm128 xmm8, 040h
	movaps xmmword ptr [rsp + 050h], xmm9
	.savexmm128 xmm9, 050h
	movaps xmmword ptr [rsp + 060h], xmm10
	.savexmm128 xmm10, 060h
	movaps xmmword ptr [rsp + 070h], xmm11
	.savexmm128 xmm11, 070h
	movaps xmmword ptr [rsp + 080h], xmm12
	.savexmm128 xmm12, 080h
	movaps xmmword ptr [rsp + 090h], xmm13
	.savexmm128 xmm13, 090h
	movaps xmmword ptr [rsp + 0A0h], xmm14
	.savexmm128 xmm14, 0A0h
	movaps xmmword ptr [rsp + 0B0h], xmm15
	.savexmm128 xmm15, 0B0h
	.endprolog

	mov rax, rcx
	mov rcx, rdx
	mov rbx, 01111111111111111h
	mov rbp, 02222222222222222h
	mov rsi, 03333333333333333h
	mov rdi, 04444444444444444h
	mov r12, 05555555555555555h
	mov r13, 06666666666666666h
	mov r14, 07777777777777777h
	mov r15, 08888888888888888h
	FOR reg, <xmm6, xmm7, xmm8, xmm9, xmm10, xmm11, xmm12, xmm13, xmm14, xmm15>
		movaps reg, xmmword ptr pattern
	ENDM
	call rax

	xor r11d, r11d
	mov rcx, 01111111111111111h
	cmp rbx, rcx
	je @F
	bts r11d, 0
@@:
	mov rcx, 02222222222222222h
	cmp rbp, rcx
	je @F
	bts r11d, 1
@@:
	mov rcx, 03333333333333333h
	cmp rsi, rcx
	je @F
	bts r11d, 2
@@:
	mov rcx, 04444444444444444h
	cmp rdi, rcx
	je @F
	bts r11d, 3
@@:
	mov rcx, 05555555555555555h
	cmp r12, rcx
	je @F
	bts r11d, 4
@@:
	mov rcx, 06666666666666666h
	cmp r13, rcx
	je @F
	bts r11d, 5
@@:
	mov rcx, 07777777777777777h
	cmp r14, rcx
	je @F
	bts r11d, 6
@@:
	mov rcx, 08888888888888888h
	cmp r15, rcx
	je @F
	bts r11d, 7
@@:
	n = 8
	FOR reg, <xmm6, xmm7, xmm8, xmm9, xmm10, xmm11, xmm12, xmm13, xmm14, xmm15>
		movaps xmm5, xmmword ptr pattern
		pcmpeqb xmm5, reg
		pmovmskb ecx, xmm5
		cmp ecx, 0FFFFh
		je @F
		bts r11d, n
	@@:
		n = n + 1
	ENDM
	mov eax, r11d

	movaps xmm6, xmmword ptr [rsp + 020h]
	movaps xmm7, xmmword ptr [rsp + 030h]
	movaps xmm8, xmmword ptr [rsp + 040h]
	movaps xmm9, xmmword ptr [rsp + 050h]
	movaps xmm10, xmmword ptr [rsp + 060h]
	movaps xmm11, xmmword ptr [rsp + 070h]
	movaps xmm12, xmmword ptr [rsp + 080h]
	movaps xmm13, xmmword ptr [rsp + 090h]
	movaps xmm14, xmmword ptr [rsp + 0A0h]
	movaps xmm15, xmmword ptr [rsp + 0B0h]
	add rsp, 0C8h
	pop r15
	pop r14
	pop r13
	pop r12
	pop rdi
	pop rsi
	pop rbx
	pop rbp
	ret
F4MP_TestCallChecked ENDP

END
