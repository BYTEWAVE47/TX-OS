/*
 * TX/OS - kernel/lib/kstring.S
 * Tuned i386 baseline implementations of the hot memory routines.
 *
 * i386 has no SSE/MMX baseline, so these use 32-bit integer moves and the
 * hardware string engine.  The exported pairs (kmemset/memset, etc.) are
 * aliases for one implementation so compiler-generated calls and explicit
 * kernel calls share the same code.  All routines preserve the callee-saved
 * registers, return with DF clear, and are interrupt-handler safe.
 */
    .text

/*
 * void *kmemset(void *dst, int value, size_t count)
 * Fill with the low byte of value; 32-bit stores for full dwords then
 * up to three trailing bytes.
 */
    .global kmemset
    .global memset
kmemset:
memset:
    pushl %edi
    pushl %esi
    movl 12(%esp), %edi             /* dst */
    movl 16(%esp), %eax             /* value */
    movl 20(%esp), %ecx             /* count */
    movl %edi, %esi                 /* return value */
    testl %ecx, %ecx
    jz .Lms_done

    movzbl %al, %eax
    imull $0x01010101, %eax, %eax   /* replicate byte across EAX */
    movl %ecx, %edx
    shrl $2, %ecx
    cld
    jz .Lms_bytes
    rep stosl
.Lms_bytes:
    andl $3, %edx
    movl %edx, %ecx
    rep stosb

.Lms_done:
    movl %esi, %eax
    popl %esi
    popl %edi
    ret

/*
 * void *kmemcpy(void *dst, const void *src, size_t count)
 * Forward copy, 32-bit chunks followed by the tail bytes.
 */
    .global kmemcpy
    .global memcpy
kmemcpy:
memcpy:
    pushl %edi
    pushl %esi
    movl 12(%esp), %edi             /* dst */
    movl 16(%esp), %esi             /* src */
    movl 20(%esp), %ecx             /* count */
    movl %edi, %eax                 /* return value */
    cld
    movl %ecx, %edx
    shrl $2, %ecx
    jz .Lmc_bytes
    rep movsl
.Lmc_bytes:
    andl $3, %edx
    movl %edx, %ecx
    rep movsb
    popl %esi
    popl %edi
    ret

/*
 * void *kmemmove(void *dst, const void *src, size_t count)
 * Direction is chosen from the relative addresses: forward when dst < src,
 * backward when dst > src so overlapping moves are safe.
 */
    .global kmemmove
    .global memmove
kmemmove:
memmove:
    pushl %edi
    pushl %esi
    pushl %ebx
    movl 16(%esp), %edi             /* dst */
    movl 20(%esp), %esi             /* src */
    movl 24(%esp), %ecx             /* count */
    movl %edi, %eax                 /* return value */
    testl %ecx, %ecx
    jz .Lmm_done
    cmpl %esi, %edi
    je .Lmm_done
    jb .Lmm_forward

    /* Backward: start at the end and copy trailing bytes, then dwords. */
    leal (%edi, %ecx), %edi
    leal (%esi, %ecx), %esi
    movl %ecx, %ebx
    andl $3, %ebx                   /* trailing byte count */
    shrl $2, %ecx                   /* dword count */
    movl %ecx, %edx
    movl %ebx, %ecx
    std
    rep movsb
    movl %edx, %ecx
    rep movsl
    cld
    jmp .Lmm_done

.Lmm_forward:
    cld
    movl %ecx, %edx
    shrl $2, %ecx
    jz .Lmm_fbytes
    rep movsl
.Lmm_fbytes:
    andl $3, %edx
    movl %edx, %ecx
    rep movsb

.Lmm_done:
    popl %ebx
    popl %esi
    popl %edi
    ret

/*
 * int kmemcmp(const void *a, const void *b, size_t count)
 * Unsigned byte comparison; returns the difference of the first differing
 * pair or zero.
 */
    .global kmemcmp
    .global memcmp
kmemcmp:
memcmp:
    pushl %edi
    pushl %esi
    movl 12(%esp), %esi             /* a */
    movl 16(%esp), %edi             /* b */
    movl 20(%esp), %ecx             /* count */
    testl %ecx, %ecx
    jz .Lcmp_equal
    cld
    repe cmpsb
    je .Lcmp_equal
    movzbl -1(%esi), %eax
    movzbl -1(%edi), %edx
    subl %edx, %eax
    popl %esi
    popl %edi
    ret
.Lcmp_equal:
    xorl %eax, %eax
    popl %esi
    popl %edi
    ret
