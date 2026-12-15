# x86-64 System V: int asm_add(int a, int b)
.global asm_add
.type asm_add, @function
asm_add:
    movl %edi, %eax
    addl %esi, %eax
    ret
