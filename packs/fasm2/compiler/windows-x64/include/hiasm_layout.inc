; Geometry is stored in logical pixels at 96 DPI, font sizes in points.
HIASM_WM_DPICHANGED = 02e0h

struct HiasmFont
  family dq ?
  points dd ?
  flags dd ?
  charset dd ?
  padding dd ?
ends

struct HiasmControl
  window dq ?
  font dq ?
  x dd ?
  y dd ?
  width dd ?
  height dd ?
  dropdown dd ?
  padding dd ?
  fontFamily dq ?
  fontPoints dd ?
  fontFlags dd ?
  fontCharset dd ?
  fontPadding dd ?
ends

struct HiasmNonClientMetrics
  size dd ?
  borderWidth dd ?
  scrollWidth dd ?
  scrollHeight dd ?
  captionWidth dd ?
  captionHeight dd ?
  captionFont LOGFONT
  smallCaptionWidth dd ?
  smallCaptionHeight dd ?
  smallCaptionFont LOGFONT
  menuWidth dd ?
  menuHeight dd ?
  menuFont LOGFONT
  statusFont LOGFONT
  messageFont LOGFONT
  paddedBorder dd ?
ends

macro hiasm_layout_data
  hiasm_dpi dd 96
  hiasm_system_dpi dd 96
  align 8
  hiasm_form_font dq 0
  hiasm_default_font du 'Segoe UI',0
  hiasm_user32 du 'user32.dll',0
  iterate function, SetProcessDpiAwarenessContext, SetProcessDPIAware, GetDpiForWindow, AdjustWindowRectExForDpi, SystemParametersInfoForDpi
    hiasm_name_#function db `function,0
    align 8
    hiasm_api_#function dq 0
  end iterate
end macro

macro hiasm_layout_code
proc hiasm_enable_dpi uses rbx
  local screen:QWORD
  invoke GetModuleHandleW,hiasm_user32
  mov rbx,rax
  iterate function, SetProcessDpiAwarenessContext, SetProcessDPIAware, GetDpiForWindow, AdjustWindowRectExForDpi, SystemParametersInfoForDpi
    invoke GetProcAddress,rbx,hiasm_name_#function
    mov [hiasm_api_#function],rax
  end iterate
  cmp [hiasm_api_SetProcessDpiAwarenessContext],0
  je .system
  invoke hiasm_api_SetProcessDpiAwarenessContext,-4 ; PER_MONITOR_AWARE_V2
  test eax,eax
  jnz .measure
  invoke hiasm_api_SetProcessDpiAwarenessContext,-3 ; PER_MONITOR_AWARE
  test eax,eax
  jnz .measure
.system:
  cmp [hiasm_api_SetProcessDPIAware],0
  je .measure
  invoke hiasm_api_SetProcessDPIAware
.measure:
  invoke GetDC,0
  test rax,rax
  jz .done
  mov [screen],rax
  invoke GetDeviceCaps,rax,88 ; LOGPIXELSX
  test eax,eax
  jle .release
  mov [hiasm_system_dpi],eax
  mov [hiasm_dpi],eax
.release:
  invoke ReleaseDC,0,[screen]
.done:
  ret
endp

proc hiasm_scale
  invoke MulDiv,ecx,[hiasm_dpi],96
  ret
endp

proc hiasm_fit_form window,style,exstyle,width,height
  local area:RECT
  mov [window],rcx
  mov [style],rdx
  mov [exstyle],r8
  mov [width],r9
  cmp [hiasm_api_GetDpiForWindow],0
  je .geometry
  invoke hiasm_api_GetDpiForWindow,[window]
  test eax,eax
  jz .geometry
  mov [hiasm_dpi],eax
.geometry:
  mov [area.left],0
  mov [area.top],0
  fastcall hiasm_scale,dword [width]
  mov [area.right],eax
  fastcall hiasm_scale,dword [height]
  mov [area.bottom],eax
  cmp [hiasm_api_AdjustWindowRectExForDpi],0
  je .legacy
  invoke hiasm_api_AdjustWindowRectExForDpi,addr area,dword [style],0,dword [exstyle],[hiasm_dpi]
  test eax,eax
  jnz .resize
.legacy:
  invoke AdjustWindowRectEx,addr area,dword [style],0,dword [exstyle]
.resize:
  mov eax,[area.right]
  sub eax,[area.left]
  mov dword [width],eax
  mov edx,[area.bottom]
  sub edx,[area.top]
  mov dword [height],edx
  invoke SetWindowPos,[window],0,0,0,dword [width],dword [height],SWP_NOMOVE or SWP_NOZORDER or SWP_NOACTIVATE
  ret
endp

proc hiasm_make_font uses rbx, spec
  local height:DWORD, weight:DWORD, italic:DWORD, underline:DWORD, strike:DWORD
  mov rbx,rcx
  invoke MulDiv,[rbx+HiasmFont.points],[hiasm_dpi],72
  neg eax
  mov [height],eax
  mov [weight],FW_NORMAL
  test dword [rbx+HiasmFont.flags],1
  jz .style
  mov [weight],FW_BOLD
.style:
  mov eax,[rbx+HiasmFont.flags]
  mov ecx,eax
  shr ecx,1
  and ecx,1
  mov [italic],ecx
  mov edx,eax
  shr edx,2
  and edx,1
  mov [underline],edx
  shr eax,3
  and eax,1
  mov [strike],eax
  invoke CreateFontW,[height],0,0,0,[weight],[italic],[underline],[strike],[rbx+HiasmFont.charset],0,0,0,0,[rbx+HiasmFont.family]
  ret
endp

proc hiasm_message_font
  local metrics:HiasmNonClientMetrics
  mov [metrics.size],sizeof.HiasmNonClientMetrics
  cmp [hiasm_api_SystemParametersInfoForDpi],0
  je .legacy
  invoke hiasm_api_SystemParametersInfoForDpi,SPI_GETNONCLIENTMETRICS,sizeof.HiasmNonClientMetrics,addr metrics,0,[hiasm_dpi]
  test eax,eax
  jnz .create
.legacy:
  invoke SystemParametersInfoW,SPI_GETNONCLIENTMETRICS,sizeof.HiasmNonClientMetrics,addr metrics,0
  test eax,eax
  jz .fallback
  invoke MulDiv,[metrics.messageFont.lfHeight],[hiasm_dpi],[hiasm_system_dpi]
  mov [metrics.messageFont.lfHeight],eax
.create:
  invoke CreateFontIndirectW,addr metrics.messageFont
  ret
.fallback:
  fastcall hiasm_make_font,hiasm_fallback_font
  ret
endp

proc hiasm_layout_controls uses rbx rsi
  local oldFont:QWORD, font:QWORD, x:DWORD, y:DWORD, width:DWORD, height:DWORD
  local area:RECT
  if hiasm_form_has_font
    fastcall hiasm_make_font,hiasm_form_spec
  else
    fastcall hiasm_message_font
  end if
  xchg rax,[hiasm_form_font]
  mov [oldFont],rax
  mov rbx,hiasm_controls
.next:
  cmp rbx,hiasm_controls_end
  jae .done
  mov rsi,[rbx+HiasmControl.window]
  cmp dword [rbx+HiasmControl.fontPoints],0
  je .inherited
  lea rcx,[rbx+HiasmControl.fontFamily]
  fastcall hiasm_make_font,rcx
  jmp .apply
.inherited:
  xor eax,eax
.apply:
  xchg rax,[rbx+HiasmControl.font]
  mov [font],rax
  mov rax,[rbx+HiasmControl.font]
  test rax,rax
  cmovz rax,[hiasm_form_font]
  invoke SendMessageW,rsi,WM_SETFONT,rax,1
  cmp [font],0
  je .geometry
  invoke DeleteObject,[font]
.geometry:
  fastcall hiasm_scale,dword [rbx+HiasmControl.x]
  mov [x],eax
  fastcall hiasm_scale,dword [rbx+HiasmControl.y]
  mov [y],eax
  fastcall hiasm_scale,dword [rbx+HiasmControl.width]
  mov [width],eax
  fastcall hiasm_scale,dword [rbx+HiasmControl.height]
  mov [height],eax
  cmp dword [rbx+HiasmControl.dropdown],0
  je .position
  invoke GetWindowRect,rsi,addr area
  invoke SendMessageW,rsi,CB_GETITEMHEIGHT,-1,0
  add eax,[height]
  sub eax,[area.bottom]
  add eax,[area.top]
  mov edx,1
  cmp eax,edx
  cmovl eax,edx
  invoke SendMessageW,rsi,CB_SETITEMHEIGHT,-1,eax
  fastcall hiasm_scale,120
  cmp [height],eax
  jge .position
  mov [height],eax
.position:
  invoke SetWindowPos,rsi,0,[x],[y],[width],[height],SWP_NOZORDER or SWP_NOACTIVATE
  add rbx,sizeof.HiasmControl
  jmp .next
.done:
  cmp [oldFont],0
  je .return
  invoke DeleteObject,[oldFont]
.return:
  ret
endp

proc hiasm_resize_dpi uses rbx, window,dpi,rect
  local width:DWORD, height:DWORD
  mov [window],rcx
  movzx eax,dx
  test eax,eax
  jz .done
  cmp r8,0
  je .done
  mov [hiasm_dpi],eax
  mov rbx,r8
  mov eax,[rbx+RECT.right]
  sub eax,[rbx+RECT.left]
  mov [width],eax
  mov edx,[rbx+RECT.bottom]
  sub edx,[rbx+RECT.top]
  mov [height],edx
  invoke SetWindowPos,[window],0,[rbx+RECT.left],[rbx+RECT.top],[width],[height],SWP_NOZORDER or SWP_NOACTIVATE
  fastcall hiasm_layout_controls
.done:
  ret
endp
end macro
