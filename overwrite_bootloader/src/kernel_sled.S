.syntax unified
.thumb

.section .kernel_branch, "ax", %progbits
.balign 2
.thumb_func
.global _kernel_branch
_kernel_branch:
    b.w Reset_Handler
