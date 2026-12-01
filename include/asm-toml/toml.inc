# asm-toml/toml.inc — Minimal pure x86_64 GAS TOML parser for asmr.toml / asmr.lock
# Namespace prefix: asm_toml_

.ifndef ASM_TOML_INC
.equ ASM_TOML_INC, 1

.include "asmr-std/mem.inc"

# rdi = const char *toml_text (NUL-terminated)
# rsi = const char *section (e.g. "package", "dependencies", "registry")
# rdx = const char *key     (e.g. "name", "version", "assembler")
# rcx = char *out_buf
# r8  = size_t out_cap
# -> rax = 1 if found (value copied to out_buf, quotes stripped), 0 if not found
.section .text.asm_toml_get,"axG",@progbits,asm_toml_get,comdat
.globl asm_toml_get
asm_toml_get:
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq  $136, %rsp       # [rsp..127] = current section name

    movq  %rdi, %r12       # cursor
    movq  %rsi, %r13       # target section
    movq  %rdx, %r14       # target key
    movq  %rcx, %r15       # out_buf
    movq  %r8,  %rbx       # out_cap
    movb  $0, (%rsp)       # current section = ""

.Ltoml_line:
    # Skip leading whitespace
1:
    movzbl (%r12), %eax
    testl  %eax, %eax
    jz     .Ltoml_notfound
    cmpl   $' ', %eax
    je     11f
    cmpl   $'\t', %eax
    je     11f
    cmpl   $'\r', %eax
    je     11f
    cmpl   $'\n', %eax
    je     11f
    jmp    2f
11:
    incq   %r12
    jmp    1b

2:
    # Comment line?
    cmpl   $'#', %eax
    je     .Ltoml_skip_line

    # Section header [section]?
    cmpl   $'[', %eax
    jne    .Ltoml_kv
    incq   %r12
    xorq   %rcx, %rcx
21:
    movzbl (%r12), %eax
    testl  %eax, %eax
    jz     .Ltoml_notfound
    cmpl   $']', %eax
    je     22f
    cmpl   $'\n', %eax
    je     .Ltoml_line
    cmpq   $126, %rcx
    jge    211f
    movb   %al, (%rsp,%rcx,1)
    incq   %rcx
211:
    incq   %r12
    jmp    21b
22:
    movb   $0, (%rsp,%rcx,1)
    jmp    .Ltoml_skip_line

.Ltoml_kv:
    # Check if current section == target section
    movq   %rsp, %rdi
    movq   %r13, %rsi
    call   asmr_std_streq
    testl  %eax, %eax
    jz     .Ltoml_skip_line

    # Compare key at %r12 against %r14
    movq   %r12, %rdi
    movq   %r14, %rsi
3:
    movzbl (%rsi), %ecx
    testl  %ecx, %ecx
    jz     31f
    movzbl (%rdi), %eax
    cmpl   %ecx, %eax
    jne    .Ltoml_skip_line
    incq   %rdi
    incq   %rsi
    jmp    3b
31:
    # Next char must be space, tab, or '='
    movzbl (%rdi), %eax
    cmpl   $' ', %eax
    je     32f
    cmpl   $'\t', %eax
    je     32f
    cmpl   $'=', %eax
    jne    .Ltoml_skip_line
32:
    movzbl (%rdi), %eax
    cmpl   $' ', %eax
    je     321f
    cmpl   $'\t', %eax
    je     321f
    jmp    33f
321:
    incq   %rdi
    jmp    32b
33:
    cmpl   $'=', %eax
    jne    .Ltoml_skip_line
    incq   %rdi
    # Skip whitespace after '='
34:
    movzbl (%rdi), %eax
    cmpl   $' ', %eax
    je     341f
    cmpl   $'\t', %eax
    je     341f
    jmp    35f
341:
    incq   %rdi
    jmp    34b
35:
    # If quoted string "...", extract inside quotes
    cmpl   $'"', %eax
    jne    36f
    incq   %rdi
    xorq   %rcx, %rcx
    leaq   -1(%rbx), %rdx
351:
    movzbl (%rdi), %eax
    testl  %eax, %eax
    jz     352f
    cmpl   $'"', %eax
    je     352f
    cmpl   $'\n', %eax
    je     352f
    cmpq   %rdx, %rcx
    jge    352f
    movb   %al, (%r15,%rcx,1)
    incq   %rcx
    incq   %rdi
    jmp    351b
352:
    movb   $0, (%r15,%rcx,1)
    movl   $1, %eax
    jmp    .Ltoml_done

36:
    # Unquoted value up to newline / '#' / '\r'
    xorq   %rcx, %rcx
    leaq   -1(%rbx), %rdx
361:
    movzbl (%rdi), %eax
    testl  %eax, %eax
    jz     362f
    cmpl   $'\n', %eax
    je     362f
    cmpl   $'\r', %eax
    je     362f
    cmpl   $'#', %eax
    je     362f
    cmpq   %rdx, %rcx
    jge    362f
    movb   %al, (%r15,%rcx,1)
    incq   %rcx
    incq   %rdi
    jmp    361b
362:
    # Trim trailing spaces
    testq  %rcx, %rcx
    jz     363f
    cmpb   $' ', -1(%r15,%rcx,1)
    jne    363f
    decq   %rcx
    jmp    362b
363:
    movb   $0, (%r15,%rcx,1)
    movl   $1, %eax
    jmp    .Ltoml_done

.Ltoml_skip_line:
    movzbl (%r12), %eax
    testl  %eax, %eax
    jz     .Ltoml_notfound
    incq   %r12
    cmpl   $'\n', %eax
    jne    .Ltoml_skip_line
    jmp    .Ltoml_line

.Ltoml_notfound:
    xorl   %eax, %eax
.Ltoml_done:
    addq   $136, %rsp
    popq   %r15
    popq   %r14
    popq   %r13
    popq   %r12
    popq   %rbx
    ret

# Iterate all key = "val" entries in a [section]
# rdi = const char *toml_text
# rsi = const char *section
# rdx = callback fn(rdi=key_cstr, rsi=val_cstr, rdx=user_ctx)
# rcx = void *user_ctx
# -> rax = number of entries visited
.section .text.asm_toml_iter_section,"axG",@progbits,asm_toml_iter_section,comdat
.globl asm_toml_iter_section
asm_toml_iter_section:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq  $408, %rsp       # [0..127]=cur_sec, [128..255]=key, [256..383]=val, [384]=count

    movq  %rdi, %r12       # cursor
    movq  %rsi, %r13       # target section
    movq  %rdx, %r14       # cb
    movq  %rcx, %r15       # user_ctx
    movb  $0, 0(%rsp)
    movq  $0, 384(%rsp)

.Lit_line:
1:
    movzbl (%r12), %eax
    testl  %eax, %eax
    jz     .Lit_done
    cmpl   $' ', %eax
    je     11f
    cmpl   $'\t', %eax
    je     11f
    cmpl   $'\r', %eax
    je     11f
    cmpl   $'\n', %eax
    je     11f
    jmp    2f
11:
    incq   %r12
    jmp    1b

2:
    cmpl   $'#', %eax
    je     .Lit_skip
    cmpl   $'[', %eax
    jne    .Lit_kv
    incq   %r12
    xorq   %rcx, %rcx
21:
    movzbl (%r12), %eax
    testl  %eax, %eax
    jz     .Lit_done
    cmpl   $']', %eax
    je     22f
    cmpl   $'\n', %eax
    je     .Lit_line
    cmpq   $126, %rcx
    jge    211f
    movb   %al, 0(%rsp,%rcx,1)
    incq   %rcx
211:
    incq   %r12
    jmp    21b
22:
    movb   $0, 0(%rsp,%rcx,1)
    jmp    .Lit_skip

.Lit_kv:
    movq   %rsp, %rdi
    movq   %r13, %rsi
    call   asmr_std_streq
    testl  %eax, %eax
    jz     .Lit_skip

    # Parse key up to space/tab/'='
    xorq   %rcx, %rcx
    movq   %r12, %rbx
3:
    movzbl (%rbx), %eax
    testl  %eax, %eax
    jz     .Lit_done
    cmpl   $'\n', %eax
    je     .Lit_skip
    cmpl   $'=', %eax
    je     31f
    cmpl   $' ', %eax
    je     31f
    cmpl   $'\t', %eax
    je     31f
    cmpq   $126, %rcx
    jge    30f
    movb   %al, 128(%rsp,%rcx,1)
    incq   %rcx
30:
    incq   %rbx
    jmp    3b
31:
    movb   $0, 128(%rsp,%rcx,1)
    testq  %rcx, %rcx
    jz     .Lit_skip
    # Advance to '='
32:
    movzbl (%rbx), %eax
    cmpl   $' ', %eax
    je     321f
    cmpl   $'\t', %eax
    je     321f
    jmp    33f
321:
    incq   %rbx
    jmp    32b
33:
    cmpl   $'=', %eax
    jne    .Lit_skip
    incq   %rbx
34:
    movzbl (%rbx), %eax
    cmpl   $' ', %eax
    je     341f
    cmpl   $'\t', %eax
    je     341f
    jmp    35f
341:
    incq   %rbx
    jmp    34b
35:
    xorq   %rcx, %rcx
    cmpl   $'"', %eax
    jne    36f
    incq   %rbx
351:
    movzbl (%rbx), %eax
    testl  %eax, %eax
    jz     352f
    cmpl   $'"', %eax
    je     352f
    cmpl   $'\n', %eax
    je     352f
    cmpq   $126, %rcx
    jge    352f
    movb   %al, 256(%rsp,%rcx,1)
    incq   %rcx
    incq   %rbx
    jmp    351b
352:
    movb   $0, 256(%rsp,%rcx,1)
    jmp    37f
36:
    movzbl (%rbx), %eax
    testl  %eax, %eax
    jz     362f
    cmpl   $'\n', %eax
    je     362f
    cmpl   $'\r', %eax
    je     362f
    cmpl   $'#', %eax
    je     362f
    cmpq   $126, %rcx
    jge    362f
    movb   %al, 256(%rsp,%rcx,1)
    incq   %rcx
    incq   %rbx
    jmp    36b
362:
    movb   $0, 256(%rsp,%rcx,1)
37:
    incq   384(%rsp)
    leaq   128(%rsp), %rdi
    leaq   256(%rsp), %rsi
    movq   %r15, %rdx
    call   *%r14

.Lit_skip:
    movzbl (%r12), %eax
    testl  %eax, %eax
    jz     .Lit_done
    incq   %r12
    cmpl   $'\n', %eax
    jne    .Lit_skip
    jmp    .Lit_line

.Lit_done:
    movq   384(%rsp), %rax
    addq   $408, %rsp
    popq   %r15
    popq   %r14
    popq   %r13
    popq   %r12
    popq   %rbx
    popq   %rbp
    ret

.text
.endif
