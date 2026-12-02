; SPDX-License-Identifier: GPL-3.0-or-later
; 8086 DOS diagnostic: 640x480x16, planar read/write, BIOS and mode preservation.
bits 16
cpu 8086
org 0x100
  push cs
  pop ds
  sti
  mov ax, 0x0012
  int 0x10
  mov ah, 0x0f
  int 0x10
  cmp al, 0x12
  jne failed
  mov ax, 0xa000
  mov es, ax
  xor di, di
  cld
  mov dx, 0x3c4
  mov ax, 0x0f02
  out dx, ax
  mov dx, 0x3ce
  mov ax, 0xff08
  out dx, ax
  mov ax, 0x0205
  out dx, ax
  mov bx, 480
.row:
  xor ax, ax
.color:
  mov cx, 5
  rep stosb
  inc al
  cmp al, 16
  jne .color
  dec bx
  jnz .row
  ; Read-map selection and color comparison must agree with the drawn stripes.
  mov dx, 0x3ce
  mov ax, 0x0004
  out dx, ax
  cmp byte [es:5], 255
  jne failed
  mov ax, 0x0104
  out dx, ax
  cmp byte [es:5], 0
  jne failed
  mov ax, 0x0502
  out dx, ax
  mov ax, 0x0f07
  out dx, ax
  mov ax, 0x0a05
  out dx, ax
  cmp byte [es:25], 255
  jne failed
  cmp byte [es:20], 0
  jne failed
  mov cx, 639
  mov dx, 479
  mov ax, 0x0c06
  int 0x10
  mov ah, 0x0d
  int 0x10
  cmp al, 6
  jne failed
  mov ax, 0x0092
  int 0x10
  mov ah, 0x0d
  int 0x10
  cmp al, 6
  jne failed
  mov ax, 0x0c0f
  int 0x10
  mov bh, 0
  mov dx, 0x0101
  mov ah, 2
  int 0x10
  mov si, title
.text:
  lodsb
  test al, al
  jz .wait
  mov bx, 15
  mov ah, 0x0e
  int 0x10
  jmp .text
.wait:
  xor ax, ax
  int 0x16
  mov dx, pass_msg
  jmp done
failed:
  mov dx, fail_msg
done:
  push dx
  mov ax, 3
  int 0x10
  pop dx
  mov ah, 9
  int 0x21
  mov ax, 0x4c00
  int 0x21
title db 'VGA 640x480: 16 color stripes. Press a key to return.',0
pass_msg db 'VGA12: PASS. Check all 16 stripes and the BIOS text visually.',13,10,'$'
fail_msg db 'VGA12: FAIL or mode unavailable. Check internal RAM and firmware.',13,10,'$'
