.section .multiboot
    .align 4
    .long 0x1BADB002      /* magic number multiboot */
    .long 0x00            /* flags */
    .long -(0x1BADB002+0x00)

.section .text
.global start
.type start, @function

start:
    /* Llamamos a kernel_main (definido en kernel.c). */
    call kernel_main

.halt:
    cli     /* clear interrupts - deshabilita interrupciones */
    hlt     /* halt CPU - espera próxima interrupción */
    jmp .halt
