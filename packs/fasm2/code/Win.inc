Element Win

LocalConst
  cIndex = cIndex + 1
  Self#.id = cIndex
  Self#.MessageMap.use = 0

  irp event,onCreate,onPaint,onResize,onSetFocus,onKillFocus,onKeyDown,onKeyUp,onChar,onMouseDown,onMouseMove,onMouseUp,onDblClick,onActivate,onDeactivate,cEvents \{
    if defined Self#.\#event\#.use
      Self#.MessageMap.use = Self#.MessageMap.use + Self#.\#event\#.use
    end if
  \}

LocalProc
  local lbl
  virtual at 0
    label lbl dword
    irp x,hwnd,wmsg,wparam,lparam,_data,Self#.finish,Self#.exit \{ x equ lbl \}
    ClassName#.MessageMap Self,Parent
    restore hwnd,wmsg,wparam,lparam,_data,Self#.finish,Self#.exit
    Self#.MessageMap.use = Self#.MessageMap.use + $-$$
  end virtual

  local inactive,noactivate,nocommand,finish,exit
  Self#.finish equ finish
  Self#.exit equ exit
  proc Self#.WindowProc hwnd,wmsg,wparam,lparam
    locals
      _data dd ?
    endl
    if Self#.offset>0
      lea ebx,[esi-Self#.offset]
    end if
    ClassName#.MessageMap Self,Parent
    OnMessage WM_CREATE,Self,onCreate,0,data_null
    OnMessage WM_PAINT,Self,onPaint,0,data_null
    OnMessage WM_SIZE,Self,onResize,0,data_null
    OnMessage WM_SETFOCUS,Self,onSetFocus,0,data_null
    OnMessage WM_KILLFOCUS,Self,onKillFocus,0,data_null
    OnMessage WM_KEYDOWN,Self,onKeyDown,[wparam],data_int
    OnMessage WM_KEYUP,Self,onKeyUp,[wparam],data_int
    OnMessage WM_CHAR,Self,onChar,[wparam],data_int
    OnMessage WM_MOUSEMOVE,Self,onMouseMove,[wparam],data_int,,THIWin.SaveMousePos
    OnMessage <WM_LBUTTONUP,WM_RBUTTONUP,WM_MBUTTONUP>,Self,onMouseUp,[wparam],data_int,,THIWin.SaveMousePos
    OnMessage <WM_LBUTTONDOWN,WM_RBUTTONDOWN,WM_MBUTTONDOWN>,Self,onMouseDown,[wparam],data_int,,THIWin.SaveMousePos
    OnMessage <WM_LBUTTONDBLCLK,WM_RBUTTONDBLCLK,WM_MBUTTONDBLCLK>,Self,onDblClick,[wparam],data_int,,THIWin.SaveMousePos
    if Self#.onActivate.use eq 1 | Self#.onDeactivate.use eq 1
      cmp [wmsg],WM_ACTIVATE
      jne noactivate
      cmp word [wparam],WA_INACTIVE
      je inactive
      Self#.onActivate 0,data_null
      jmp finish
    inactive:
      Self#.onDeactivate 0,data_null
      jmp finish
    noactivate:
    end if
    if Self#.cEvents.use eq 1
      cmp [wmsg],WM_COMMAND
      jne nocommand
      Self#.cEvents
    nocommand:
    end if
  exit:
    xor eax,eax
    ret
  finish:
    mov eax,-1
    ret
  endp

Vars
  Self THIWin

PointWork doVisible
  \local res
  ToInteger res,data,data.type
  if res eqtype 0
    if res = 0
      invoke ShowWindow,[Self#.hwnd],SW_HIDE
    else
      invoke ShowWindow,[Self#.hwnd],SW_SHOW
    end if
  else
    mov_ex eax,res
    or eax,eax
    ;mov eax,SW_HIDE ;SW_HIDE=0
    jz @f
    mov eax,SW_SHOW
@@:   invoke ShowWindow,[Self#.hwnd],eax
  end if
EndPoint

PointWork doEnabled
  \local res
  ToInteger res,data,data.type
  if res eqtype 0
    if res = 0
      invoke EnableWindow,[Self#.hwnd],0
    else
      invoke EnableWindow,[Self#.hwnd],1
    end if
  else
    mov_ex eax,res
    or eax,eax
    jz @f
    mov eax,1
@@:   invoke EnableWindow,[Self#.hwnd],eax
  end if
EndPoint

PointWork doColor
  \local res
  ToInteger res,data,data.type
  lea ecx,[Self]
  stdcall Control.SetColor,ecx,res
  invoke InvalidateRect,[Self#.hwnd],0,1
EndPoint

PointWork doCursor
  \local res
  ToInteger res,data,data.type
  mov [Self#.Cursor],res
EndPoint

PointWork doCaption
  \local res
  ReadStr res,data,data.type,Self#.Caption,0
  invoke SendMessage,[Self#.hwnd],WM_SETTEXT,0,res
EndPoint

PointWork doFont
  \local res
  ToInteger res,data,data.type
  mov_ex eax,res
  mov edx,[eax+4]
  mov [Self#.TextColor],edx
  invoke SendMessage,[Self#.hwnd],WM_SETFONT,[eax],1
EndPoint

PointWork doLeft
  \local res
  stdcall GetWindowPos,[Self#.hwnd],__rtl_temp_rect
  ToInteger res,data,data.type
  invoke SetWindowPos,[Self#.hwnd],0,res,[__rtl_temp_rect.top],0,0,SWP_NOSIZE+SWP_NOZORDER
EndPoint

PointWork doTop
  \local res
  stdcall GetWindowPos,[Self#.hwnd],__rtl_temp_rect
  ToInteger res,data,data.type
  invoke SetWindowPos,[Self#.hwnd],0,[__rtl_temp_rect.left],res,0,0,SWP_NOSIZE+SWP_NOZORDER
EndPoint

PointWork doWidth
  \local res
  stdcall GetWindowPos,[Self#.hwnd],__rtl_temp_rect
  push SWP_NOMOVE+SWP_NOZORDER
  mov eax,[__rtl_temp_rect.bottom]
  sub eax,[__rtl_temp_rect.top]
  push eax
  ToInteger res,data,data.type
  invoke SetWindowPos,[Self#.hwnd],0,0,0,res
EndPoint

PointWork doHeight
  \local res
  stdcall GetWindowPos,[Self#.hwnd],__rtl_temp_rect
  push SWP_NOMOVE+SWP_NOZORDER
  ToInteger res,data,data.type
  push res
  mov eax,[__rtl_temp_rect.right]
  sub eax,[__rtl_temp_rect.left]
  invoke SetWindowPos,[Self#.hwnd],0,0,0,eax
EndPoint

PointWork doAlign
  \local res
  ToInteger res,data,data.type
  mov_ex eax,res
  mov [Self#.Align],eax
  invoke GetParent,[Self#.hwnd]
  stdcall AlignChildWindows,eax
EndPoint

PointWork doSendToBack
  invoke SetWindowPos,[Self#.hwnd],HWND_BOTTOM,0,0,0,0,SWP_NOMOVE+SWP_NOSIZE
EndPoint

PointWork doBringToFront
  invoke SetWindowPos,[Self#.hwnd],HWND_TOP,0,0,0,0,SWP_NOMOVE+SWP_NOSIZE
EndPoint

PointVar Handle,data_int
  result equ [Self#.hwnd]
EndPoint

PointVar Left,data_int
  stdcall GetWindowPos,[Self#.hwnd],__rtl_temp_rect
  result equ [__rtl_temp_rect.left]
EndPoint

PointVar Top,data_int
  stdcall GetWindowPos,[Self#.hwnd],__rtl_temp_rect
  result equ [__rtl_temp_rect.top]
EndPoint

PointVar Width,data_int
  stdcall GetWindowPos,[Self#.hwnd],__rtl_temp_rect
  mov eax,[__rtl_temp_rect.right]
  sub eax,[__rtl_temp_rect.left]
  result equ eax
EndPoint

PointVar Height,data_int
  stdcall GetWindowPos,[Self#.hwnd],__rtl_temp_rect
  mov eax,[__rtl_temp_rect.bottom]
  sub eax,[__rtl_temp_rect.top]
  result equ eax
EndPoint

PointVar Caption,data_str
  mov edx,__rtl_temp_str
  mov eax,256
  call __strsetlength
  invoke SendMessage,[Self#.hwnd],WM_GETTEXT,256,[__rtl_temp_str]
  result equ [__rtl_temp_str]
EndPoint

PointVar MouseX,data_int
  mov ax,word [Self#.MousePos]
  cwde
  result equ eax
EndPoint

PointVar MouseY,data_int
  mov ax,word [Self#.MousePos+2]
  cwde
  result equ eax
EndPoint

EndElement

macro NewWindow Self,Parent,wnd_class,wnd_text,style,style_ex {
  local hasparent,ws,wsx,addheight

  hasparent equ 1
  match =0,Parent \{ restore hasparent \}

  if style eq
    ws = 0
  else
    ws = style
  end if

  if style_ex eq
    wsx = 0
  else
    wsx = style_ex
  end if

  if defined Self#.prop.Enabled
    if Self#.prop.Enabled = 0
      ws = ws or WS_DISABLED
    end if
  end if

  if defined Self#.prop.BorderStyle
    if ws and WS_CHILD > 0 & Self#.prop.BorderStyle > 0
      wsx = wsx or WS_EX_CLIENTEDGE
    end if
  end if

  if defined Self#.prop.Alignment
    if Self#.prop.Alignment = 0
      ws = ws or SS_LEFT
    else if Self#.prop.Alignment = 1
      ws = ws or SS_RIGHT
    else if Self#.prop.Alignment = 2
      ws = ws or SS_CENTER
    end if
  end if

  if wnd_class eq combobox_class
    addheight=100
  else
    addheight=0
  end if

  if Self#.prop.Transparent eq 1
    wsx = wsx or WS_EX_TRANSPARENT
  end if

  push esi
  lea esi,[Self]

  if Self#.MessageMap.use > 0
    mov [pControl.ctlWP],Self#.WindowProc
  else
    mov [pControl.ctlWP],0
  end if

  mov [pControl.Color],-1
  if defined Self#.prop.Color & ~ Self#.prop.Transparent eq 1
    stdcall Control.SetColor,esi,Self#.prop.Color
  end if

  if defined Self#.prop.TabOrder
    mov [pControl.TabOrder],Self#.prop.TabOrder
  else
    mov [pControl.TabOrder],0
  end if

  if defined Self#.prop.Cursor
    mov [pControl.Cursor],Self#.prop.Cursor
  else
    mov [pControl.Cursor],crDefault
  end if

  if defined Self#.prop.Align
    mov [pControl.Align],Self#.prop.Align
  else
    mov [pControl.Align],caNone
  end if
  mov [pControl.Aligning],0

  mov [pControl.HoverProc],0

  if defined Self#.prop.ModeSp
    if Self#.prop.ModeSp > 0
      mov [pControl.ColorSp],Self#.prop.ColorSp
      mov dword [pControl.MinOwn],Self#.prop.MinRest shl 16 + Self#.prop.MinOwn
      GetParentData ecx,Self,Parent,hwnd
      invoke CreateWindowEx,0,splitter_class,0,Self#.prop.ModeSp or WS_CHILD or WS_VISIBLE or WS_CLIPSIBLINGS,\
             0,0,Self#.prop.SizeSp,Self#.prop.SizeSp,ecx,0,[hinstance],esi
    end if
  end if

  if ws and WS_CHILD
    GetParentData ecx,Self,Parent,hwnd
    invoke CreateWindowEx,wsx,wnd_class,wnd_text,ws,\
           Self#.prop.Left,Self#.prop.Top,Self#.prop.Width,Self#.prop.Height+addheight,\
           ecx,Self#.id,[hinstance],esi
  else
    invoke CreateWindowEx,wsx,wnd_class,wnd_text,ws,\
           Self#.prop.Left,Self#.prop.Top,Self#.prop.Width,Self#.prop.Height+addheight,\
           0,0,[hinstance],esi
  end if
  mov [pControl.hwnd],eax
  invoke SetWindowLong,eax,GWL_USERDATA,esi
  invoke SetWindowLong,[pControl.hwnd],GWL_WNDPROC,Control.WindowProc
  mov [pControl.oldWP],eax

  if defined Self#.prop.Font.color
    if Self#.prop.ParentFont eq 1
      match =1,hasparent \{
        mov [pControl.TextColor],Parent#.prop.Font.color
        GetParentData eax,Self,Parent,hfont \}
    else
      mov [pControl.TextColor],Self#.prop.Font.color
      mov eax,Self#.prop.Font.size
      mul [ScreenDPIy]
      add eax,36 ; FontDPI/2
      idiv [FontDPI]
      invoke CreateFont,eax,0,0,0,400+(Self#.prop.Font.style and 1)*300,Self#.prop.Font.style and 2,Self#.prop.Font.style and 4,Self#.prop.Font.style and 8,Self#.prop.Font.charset,0,0,0,0,Self#.prop.Font.name
    end if
    mov [pControl.hfont],eax
    invoke  SendMessage,[pControl.hwnd],WM_SETFONT,eax,1
  end if

  if Self#.prop.Visible <> 0
    invoke ShowWindow,[pControl.hwnd],SW_SHOW
  end if

  pop esi
}

macro NewControl Self,Parent,wnd_class,wnd_text,style,style_ex {
  local ws
  if style eq
    ws = WS_CHILD or WS_CLIPSIBLINGS
  else
    ws = WS_CHILD or WS_CLIPSIBLINGS or style
  end if
  NewWindow Self,Parent,wnd_class,wnd_text,ws,style_ex
}

macro DestroyControl Self,Parent {

  mov eax,[Self#.Color]
  or eax,eax
  js @f
  invoke DeleteObject,[Self#.hbrush]
@@:

  if Self#.prop.ParentFont eq 0
    invoke DeleteObject,[Self#.hfont]
  end if

  invoke DestroyWindow,[Self#.hwnd]

}
