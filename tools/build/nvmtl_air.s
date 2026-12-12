// Beta 11 x86_64 NVMTLDriver, nvmtl_gl_uniform_index, [0x20875, 0x20964).
// The local labels at the end denote existing data, stubs and the cleanup
// path in this one image. Only the two labelled intervals are staged.
// The prologue has retained the input in r15 and tested its class in al.
.text
.org 0x20875
    xorl    %ebx, %ebx
    movq    %rbx, -0x170(%rbp)        // no second owner of the same object
    testb   %al, %al
    je      Lmiss
    movq    Lsend(%rip), %r13
    leaq    Lkey(%rip), %r12
    movq    %r12, %rsi
    movq    %r15, %rdi
    callq   Lget                       // inherited sampler specialization first
    movq    %rax, %rdi
    callq   LretainResult
    movq    %rax, %rbx
    testq   %rax, %rax
    je      Lstage
    movq    Luint(%rip), %rsi
    movq    %rax, %rdi
    callq   *%r13
    movl    %eax, %r14d
    jmp     Lret
Lstage:
    movq    0x20(%r15), %rdi           // fn->_air
    movq    Llength(%rip), %rsi
    callq   *%r13
    testq   %rax, %rax
    jne     Lnonempty
Lmiss:
    orl     $-1, %r14d                 // UINT32_MAX, no uniform slot
Lret:
    jmp     Lout
Lnonempty:
    movq    0x18(%r15), %rdi           // fn->_stage
    movq    LisEqual(%rip), %rsi
    leaq    Lvertex(%rip), %rdx
    callq   *%r13
    leaq    Lvs(%rip), %r14
    testb   %al, %al
    jne     Lfind
    movq    0x18(%r15), %rdi
    movq    LisEqual(%rip), %rsi
    leaq    Lfragment(%rip), %rdx
    callq   *%r13
    testb   %al, %al
    je      Lmiss
    addq    $32, %r14                  // adjacent constant fs_uniform_buffer
Lfind:
    movq    0x20(%r15), %rdi
    cmpq    $0, 0x68(%r15)             // leave existing _airNames to the parser
    jne     Lfound
    movq    Lsearch(%rip), %rsi
    movq    %r14, %rdx
    pushq   $2                         // NSLiteralSearch
    popq    %rcx
    callq   *%r13
    testq   %rdx, %rdx                 // NSRange.length, nonempty literal
    jne     Lfound
    movq    %r15, %rdi
    movq    %r12, %rsi
    leaq    Lmax(%rip), %rdx           // cache @(UINT32_MAX) on this function
    pushq   $1                         // OBJC_ASSOCIATION_RETAIN_NONATOMIC
    popq    %rcx
    callq   Lset
    jmp     Lmiss
Lfound:
    movq    %rbx, -0x160(%rbp)
    movq    %r14, %rdi
    callq   *Lretain(%rip)
    movq    %rax, -0x180(%rbp)         // expected name for unmodified validation
// Fall through to nvmtl_air_names and the stock binding and access checks.
.org 0x20fe1
Lout:

// nvmtl_air_reads_function_table, [0xcbb12, 0xcbb90).
// After dispatch_once, rbx holds the nonempty AIR text. Every one of the
// eight immutable patterns contains "_function_table". Take that suffix
// from the first pattern, @air.get_function_pointer_visible_function_table.
// A possible match must still pass the driver's full eight-pattern test.
.org 0xcbb12
    movq    Lsend(%rip), %r13
    leaq    Lfirst(%rip), %rdi
    movq    Lslice(%rip), %rsi
    movl    $33, %edx
    callq   *%r13
    movq    %rax, %rdx
    movq    %rbx, %rdi
    movq    Lsearch(%rip), %rsi
    movl    $2, %ecx
    callq   *%r13
    testq   %rdx, %rdx
    je      Lfalse
    // Initialize the original 64-byte NSFastEnumerationState, then reuse
    // the stock loop's countByEnumeratingWithState: call for batch one.
    leaq    -0x100(%rbp), %rdi
    xorl    %eax, %eax
    movl    $8, %ecx
    rep stosq
    movq    Lforms(%rip), %rdi
    callq   *Lretain(%rip)
    movq    %rax, -0xb8(%rbp)
    movq    Lrange(%rip), %r13
    jmp     Lnext
// The original enumerator returns here for each nonempty batch. Its
// immutable pattern array is retained until the original cleanup path.
.org 0xcbb7f, 0x90
    movq    -0xf0(%rbp), %rax
    movq    (%rax), %r15
    xorl    %r14d, %r14d
.org 0xcbb90, 0x90
.org 0xcbbd6
Lnext:
.org 0xcbc21
Lfalse:
.org 0x176ad6
Lget:                                   // objc_getAssociatedObject
.org 0x176b36
LretainResult:                          // objc_retainAutoreleasedReturnValue
.org 0x176b42
Lset:                                   // objc_setAssociatedObject
.org 0x1ee160
Lvertex:
.org 0x1ee440
Lfragment:
.org 0x1efaa0
Lfirst:
.org 0x1f42e0
Lvs:                                    // vs_uniform_buffer
.org 0x1f7920
Lmax:
.org 0x1f8b18
Lsend:                                  // objc_msgSend
.org 0x1f8b68
Lretain:                                // objc_retain
.org 0x20e1c0
Llength:
.org 0x20e1e0
Lrange:                                 // rangeOfString:
.org 0x20e478
LisEqual:                               // isEqualToString:
.org 0x20e5c8
Luint:                                  // unsignedIntValue
.org 0x20f478
Lslice:                                 // substringFromIndex:
.org 0x210078
Lsearch:                                // rangeOfString:options:
.org 0x275860
Lforms:
.org 0x3c9408
Lkey:                                   // kNVMTLGLUniformIndex
