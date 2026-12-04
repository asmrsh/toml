# toml/toml.inc — Minimal pure x86_64 GAS TOML parser for asmr.toml / asmr.lock
# Namespace prefix: toml_

.ifndef TOML_INC
.equ TOML_INC, 1
.include "gas-macros/stack.inc"
.include "gas-macros/branch.inc"

.include "gas-macros/elf.inc"

.include "std/mem.inc"

# Load one unsigned byte into %eax and branch on the NUL terminator.
.macro toml_byte_or_end cursor, target
    movzbl (\cursor), %eax
    testl  %eax, %eax
    jz     \target
.endm

# rdi = const char *toml_text (NUL-terminated)
# rsi = const char *section (e.g. "package", "dependencies", "registry")
# rdx = const char *key     (e.g. "name", "version", "assembler")
# rcx = char *out_buf
# r8  = size_t out_cap
# -> rax = 1 if found (value copied to out_buf, quotes stripped), 0 if not found
# Jump if %eax holds a space, tab, CR or LF.
.macro toml_if_whitespace target
    .irp char, ' ', '\t', '\r', '\n'
        cmpl   $\char, %eax
        je     \target
    .endr
.endm

# Scan from %r12, storing a bracketed section name at %rsp.
.macro toml_scan_line end, next_line, skip, key
1:
    toml_byte_or_end %r12, \end
    toml_if_whitespace 11f
    jmp    2f
11:
    incq   %r12
    jmp    1b
2:
    cmpl   $'#', %eax
    je     \skip
    cmpl   $'[', %eax
    jne    \key
    incq   %r12
    xorq   %rcx, %rcx
21:
    toml_byte_or_end %r12, \end
    cmpl   $']', %eax
    je     22f
    cmpl   $'\n', %eax
    je     \next_line
    cmpq   $126, %rcx
    jge    211f
    movb   %al, (%rsp,%rcx,1)
    incq   %rcx
211:
    incq   %r12
    jmp    21b
22:
    movb   $0, (%rsp,%rcx,1)
    jmp    \skip
.endm

# Copy until a delimiter, NUL, or the output limit. Caller terminates the value.
.macro toml_copy_value cursor, dst, limit, delimiters:vararg
1:
    movzbl (\cursor), %eax
    testl  %eax, %eax
    jz     2f
    gas_je_any l, %eax, 2f, \delimiters
    cmpq   \limit, %rcx
    jge    2f
    movb   %al, \dst
    incq   %rcx
    incq   \cursor
    jmp    1b
2:
.endm

.macro toml_skip_remainder end, next_line
1:
    toml_byte_or_end %r12, \end
    incq   %r12
    cmpl   $'\n', %eax
    jne    1b
    jmp    \next_line
.endm

.gas_comdat toml_get
.globl toml_get
toml_get:
    gas_push rbx, r12, r13, r14, r15
    subq  $136, %rsp       # [rsp..127] = current section name

    movq  %rdi, %r12       # cursor
    movq  %rsi, %r13       # target section
    movq  %rdx, %r14       # target key
    movq  %rcx, %r15       # out_buf
    movq  %r8,  %rbx       # out_cap
    movb  $0, (%rsp)       # current section = ""

.Ltoml_line:
    toml_scan_line .Ltoml_notfound, .Ltoml_line, .Ltoml_skip_line, .Ltoml_kv

.Ltoml_kv:
    # Check if current section == target section
    movq   %rsp, %rdi
    movq   %r13, %rsi
    call   std_streq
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
    gas_je_space_tab l, %eax, 32f
    cmpl   $'=', %eax
    jne    .Ltoml_skip_line
32:
    gas_skip_space_tab %rdi, %eax
    cmpl   $'=', %eax
    jne    .Ltoml_skip_line
    incq   %rdi
    # Skip whitespace after '='
    gas_skip_space_tab %rdi, %eax
    # If quoted string "...", extract inside quotes
    cmpl   $'"', %eax
    jne    36f
    incq   %rdi
    xorq   %rcx, %rcx
    leaq   -1(%rbx), %rdx
    toml_copy_value %rdi, "(%r15,%rcx,1)", %rdx, $'"', $'\n'
    movb   $0, (%r15,%rcx,1)
    movl   $1, %eax
    jmp    .Ltoml_done

36:
    # Unquoted value up to newline / '#' / '\r'
    xorq   %rcx, %rcx
    leaq   -1(%rbx), %rdx
    toml_copy_value %rdi, "(%r15,%rcx,1)", %rdx, $'\n', $'\r', $'#'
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
    toml_skip_remainder .Ltoml_notfound, .Ltoml_line

.Ltoml_notfound:
    xorl   %eax, %eax
.Ltoml_done:
    addq   $136, %rsp
    gas_pop r15, r14, r13, r12, rbx
    ret

# Iterate all key = "val" entries in a [section]
# rdi = const char *toml_text
# rsi = const char *section
# rdx = callback fn(rdi=key_cstr, rsi=val_cstr, rdx=user_ctx)
# rcx = void *user_ctx
# -> rax = number of entries visited
.gas_comdat toml_iter_section
.globl toml_iter_section
toml_iter_section:
    gas_push rbp, rbx, r12, r13, r14, r15
    subq  $408, %rsp       # [0..127]=cur_sec, [128..255]=key, [256..383]=val, [384]=count

    movq  %rdi, %r12       # cursor
    movq  %rsi, %r13       # target section
    movq  %rdx, %r14       # cb
    movq  %rcx, %r15       # user_ctx
    movb  $0, 0(%rsp)
    movq  $0, 384(%rsp)

.Lit_line:
    toml_scan_line .Lit_done, .Lit_line, .Lit_skip, .Lit_kv

.Lit_kv:
    movq   %rsp, %rdi
    movq   %r13, %rsi
    call   std_streq
    testl  %eax, %eax
    jz     .Lit_skip

    # Parse key up to space/tab/'='
    xorq   %rcx, %rcx
    movq   %r12, %rbx
3:
    toml_byte_or_end %rbx, .Lit_done
    cmpl   $'\n', %eax
    je     .Lit_skip
    gas_je_any l, %eax, 31f, $'=', $' ', $'\t'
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
    gas_skip_space_tab %rbx, %eax
    cmpl   $'=', %eax
    jne    .Lit_skip
    incq   %rbx
    gas_skip_space_tab %rbx, %eax
    xorq   %rcx, %rcx
    cmpl   $'"', %eax
    jne    36f
    incq   %rbx
    toml_copy_value %rbx, "256(%rsp,%rcx,1)", $126, $'"', $'\n'
    movb   $0, 256(%rsp,%rcx,1)
    jmp    37f
36:
    toml_copy_value %rbx, "256(%rsp,%rcx,1)", $126, $'\n', $'\r', $'#'
    movb   $0, 256(%rsp,%rcx,1)
37:
    incq   384(%rsp)
    leaq   128(%rsp), %rdi
    leaq   256(%rsp), %rsi
    movq   %r15, %rdx
    call   *%r14

.Lit_skip:
    toml_skip_remainder .Lit_done, .Lit_line

.Lit_done:
    movq   384(%rsp), %rax
    addq   $408, %rsp
    gas_pop r15, r14, r13, r12, rbx, rbp
    ret

.purgem toml_byte_or_end
.purgem toml_scan_line
.purgem toml_copy_value
.purgem toml_skip_remainder

.text
.endif
