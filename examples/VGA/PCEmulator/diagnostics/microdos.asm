; SPDX-License-Identifier: GPL-3.0-or-later
; nasm -f bin microdos.asm -o MICRODOS.COM
; 8086 DOS diagnostic: VGA 13h color pattern, OPL2 tone, SB DMA1/IRQ5.
bits 16
cpu 8086
org 0x100

start:
  push cs
  pop ds
  sti
  mov ax, 0x0013
  int 0x10
  mov ax, 0xa000
  mov es, ax
  xor di, di
  mov cx, 64000
  xor ax, ax
  cld
.pixels:
  stosb
  inc al
  loop .pixels

  ; Basic channel-0 AdLib instrument, then a short tone.
  mov ax, 0x0120
  call opl
  mov ax, 0x0123
  call opl
  mov ax, 0x1040
  call opl
  mov ax, 0x0043
  call opl
  mov ax, 0xf060
  call opl
  mov ax, 0xf063
  call opl
  mov ax, 0x7780
  call opl
  mov ax, 0x7783
  call opl
  mov ax, 0x00c0
  call opl
  mov ax, 0x98a0
  call opl
  mov ax, 0x31b0
  call opl
  call ticks
  add ax, 12
  mov bx, ax
.tone:
  call ticks
  sub ax, bx
  js .tone
  mov ax, 0x11b0
  call opl

  ; Reset the DSP and check its AA response.
  mov dx, 0x226
  mov al, 1
  out dx, al
  in al, dx
  in al, dx
  xor al, al
  out dx, al
  mov dx, 0x22e
  mov cx, 0xffff
.reset:
  in al, dx
  test al, 0x80
  jnz .response
  loop .reset
  jmp failed
.response:
  mov dx, 0x22a
  in al, dx
  cmp al, 0xaa
  je .buffer
  jmp failed

.buffer:
  ; Align the physical sample buffer to 4 KiB, avoiding ISA's 64 KiB wrap.
  mov ax, cs
  mov dx, ax
  mov cl, 12
  shr dx, cl
  mov cl, 4
  shl ax, cl
  mov bx, ax
  add ax, samples
  adc dx, 0
  add ax, 4095
  adc dx, 0
  and ax, 0xf000
  mov [dma_low], ax
  mov [dma_page], dl
  sub ax, bx
  mov di, ax
  push ds
  pop es
  mov cx, 4096
.wave:
  mov ax, di
  and al, 16
  jz .low
  mov al, 192
  jmp .store
.low:
  mov al, 64
.store:
  stosb
  loop .wave

  ; Save and install IRQ5 handler.
  mov ax, 0x350d
  int 0x21
  mov [old_irq], bx
  mov [old_irq+2], es
  mov dx, irq5
  mov ax, 0x250d
  int 0x21
  in al, 0x21
  mov [old_mask], al
  and al, 0xdf
  out 0x21, al

  mov al, 5
  out 0x0a, al
  xor al, al
  out 0x0c, al
  mov ax, [dma_low]
  out 2, al
  mov al, ah
  out 2, al
  mov al, [dma_page]
  out 0x83, al
  mov al, 0xff
  out 3, al
  mov al, 0x0f
  out 3, al
  mov al, 0x49
  out 0x0b, al
  mov al, 1
  out 0x0a, al
  mov al, 0xd1
  call dsp
  mov al, 0x40
  call dsp
  mov al, 156 ; 10 kHz
  call dsp
  mov al, 0x14
  call dsp
  mov al, 0xff
  call dsp
  mov al, 0x0f
  call dsp
  call ticks
  add ax, 120 ; allow up to ~6.6 seconds even with audio underruns
  mov bx, ax
.wait:
  cmp byte [sb_done], 0
  jne .cleanup
  call ticks
  sub ax, bx
  js .wait
.cleanup:
  mov al, 0xd0
  call dsp
  mov al, 0xd3
  call dsp
  mov al, 5
  out 0x0a, al
  pushf
  cli
  mov al, [old_mask]
  out 0x21, al
  push ds
  lds dx, [old_irq]
  mov ax, 0x250d
  int 0x21
  pop ds
  popf
  cmp byte [sb_done], 0
  je failed
  mov dx, success_msg
  jmp finish
failed:
  mov dx, failure_msg
finish:
  push dx
  ; Leave the test pattern visible until a key is pressed.
  xor ax, ax
  int 0x16
  mov ax, 3
  int 0x10
  pop dx
  mov ah, 9
  int 0x21
  mov ax, 0x4c00
  int 0x21

opl: ; AL=register, AH=value
  push dx
  mov dx, 0x388
  out dx, al
  inc dx
  mov al, ah
  out dx, al
  pop dx
  ret
dsp:
  push dx
  mov dx, 0x22c
  out dx, al
  pop dx
  ret
ticks:
  push es
  xor ax, ax
  mov es, ax
  mov ax, [es:0x46c]
  pop es
  ret
irq5:
  push ax
  push dx
  mov byte [cs:sb_done], 1
  mov dx, 0x22e
  in al, dx
  mov al, 0x20
  out 0x20, al
  pop dx
  pop ax
  iret

old_irq dd 0
old_mask db 0
dma_page db 0
dma_low dw 0
sb_done db 0
success_msg db 'SB DMA1/IRQ5: PASS. Check the color pattern and both tones.',13,10,'$'
failure_msg db 'SB DSP or DMA1/IRQ5: FAIL. Check firmware and audio underruns.',13,10,'$'
align 16
samples: times 8192 db 128
