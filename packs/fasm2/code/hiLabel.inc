Element Label

BaseElements
  include 'Win.inc'
EndBase

GlobalProc
  proc Label.AutoSize self
    locals
      hdc dd ?
      len dd ?
      sz SIZE
    endl
    push esi
    mov esi,[self]
    mov edx,__rtl_temp_str
    mov eax,256
    call __strsetlength
    invoke SendMessage,[pLabel.hwnd],WM_GETTEXT,256,[__rtl_temp_str]
    mov eax,[__rtl_temp_str]
    call __strlen
    dec eax
    mov [len],eax
    invoke GetDC,[pLabel.hwnd]
    mov [hdc],eax
    invoke SendMessage,[pLabel.hwnd],WM_GETFONT,0,0
    invoke SelectObject,[hdc],eax
    lea ecx,[sz]
    invoke GetTextExtentPoint32,[hdc],[__rtl_temp_str],[len],ecx
    invoke SetWindowPos,[pLabel.hwnd],0,0,0,[sz.cx],[sz.cy],SWP_NOMOVE+SWP_NOZORDER
    invoke ReleaseDC,[pLabel.hwnd],[hdc]
    pop esi
    ret
  endp

  proc Label.HoverProc hcode,lparam
    locals
      lf LOGFONT
    endl
    mov eax,[pLabel.hfont]
    cmp eax,[pLabel.hfont_last]
    je .nofontchanges
    cmp eax,[pLabel.hfont_hover]
    je .nofontchanges
    mov [pLabel.hfont_last],eax
    invoke DeleteObject,[pLabel.hfont_hover]
    mov eax,[pLabel.TextColor]
    mov [pLabel.ColorNormal],eax
    mov eax,[pLabel.hfont]
    mov [pLabel.hfont_normal],eax
    lea eax,[lf]
    invoke GetObject,[pLabel.hfont],sizeof.LOGFONT,eax
    mov eax,[pLabel.Underline]
    mov [lf.lfUnderline],al
    lea eax,[lf]
    invoke CreateFontIndirect,eax
    mov [pLabel.hfont_hover],eax
  .nofontchanges:
    mov eax,[hcode]
    cmp eax,1
    jne .noenter
    mov eax,[pLabel.ColorHover]
    mov [pLabel.TextColor],eax
    mov eax,[pLabel.hfont_hover]
    jmp .redraw
  .noenter:
    cmp eax,3
    jne .exit
    mov eax,[pLabel.ColorNormal]
    mov [pLabel.TextColor],eax
    mov eax,[pLabel.hfont_normal]
  .redraw:
    mov [pLabel.hfont],eax
    invoke SendMessage,[pLabel.hwnd],WM_SETFONT,eax,0
    invoke InvalidateRect,[pLabel.hwnd],0,1
  .exit:
    ret
  endp

Vars
  Self#.hfont_last   dd ?
  Self#.hfont_normal dd ?
  Self#.hfont_hover  dd ?
  Self#.ColorNormal  dd ?
  Self#.ColorHover   dd ?
  Self#.Underline    dd ?

Create
  NewControl Self,Parent,static_class,Self#.prop.Caption,SS_NOPREFIX+SS_NOTIFY
  if Self#.prop.AutoSize eq 1
    lea eax,[Self]
    stdcall Label.AutoSize,eax
  end if
  if Self#.prop.Underline eq 1 | ~ Self#.prop.ColorHover eq 0
    mov [Self#.hfont_last],0
    mov [Self#.ColorHover],Self#.prop.ColorHover
    mov [Self#.Underline],Self#.prop.Underline
    mov [Self#.HoverProc],Label.HoverProc
  end if

Events
  Event Self,onClick
    Self#.onClick 0,data_null,Parent#.finish
    jmp  Parent#.finish
  EndEvent

PointWork doText
  \local res
  ReadStr res,data,data.type,Self#.Text,0
  invoke SendMessage,[Self#.hwnd],WM_SETTEXT,0,res
  if Self#.prop.AutoSize eq 1
    lea eax,[Self]
    stdcall Label.AutoSize,eax
  end if
EndPoint

PointWork doFont
  \local res
  ToInteger res,data,data.type
  mov_ex eax,res
  mov edx,[eax+4]
  mov [Self#.TextColor],edx
  invoke SendMessage,[Self#.hwnd],WM_SETFONT,[eax],1
  if Self#.prop.AutoSize eq 1
    lea eax,[Self]
    stdcall Label.AutoSize,eax
  end if
EndPoint

EndElement
