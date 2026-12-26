macro hiasm_text_data
  align 8
  hiasm_text_locked dq 0
  hiasm_empty_text du 0
end macro

macro hiasm_text_code
proc hiasm_window_text window
  local count:DWORD, buffer:QWORD
  mov [window],rcx
  invoke GetWindowTextLengthW,[window]
  inc eax
  mov [count],eax
  lea edx,[eax*2]
  invoke LocalAlloc,LPTR,rdx
  test rax,rax
  jz .done
  mov [buffer],rax
  invoke GetWindowTextW,[window],[buffer],[count]
  mov rax,[buffer]
.done:
  ret
endp

; The integer buffer belongs to the event handler. Text values remain borrowed.
proc hiasm_payload_text uses rbx, number,kind,owned
  mov qword [r8],0
  cmp edx,2 ; Fasm2::Text
  je .borrowed
  cmp edx,1 ; Fasm2::Integer
  jne .empty
  mov [number],rcx
  mov [owned],r8
  invoke LocalAlloc,LMEM_FIXED,48
  test rax,rax
  jz .empty
  mov rbx,[owned]
  mov [rbx],rax
  lea rbx,[rax+46]
  mov word [rbx],0
  mov rax,[number]
  test rax,rax
  jns .digits
  neg rax
.digits:
  mov ecx,10
.digit:
  xor edx,edx
  div rcx
  add edx,'0'
  sub rbx,2
  mov [rbx],dx
  test rax,rax
  jnz .digit
  cmp [number],0
  jge .start
  sub rbx,2
  mov word [rbx],'-'
.start:
  mov rax,rbx
  ret
.borrowed:
  test rcx,rcx
  jz .empty
  mov rax,rcx
  ret
.empty:
  lea rax,[hiasm_empty_text]
  ret
endp

proc hiasm_emit_text window,handler
  local buffer:QWORD
  mov [handler],rdx
  cmp [hiasm_text_locked],rcx
  je .done
  fastcall hiasm_window_text,rcx
  test rax,rax
  jz .done
  mov [buffer],rax
  fastcall [handler],rax,2,0
  invoke LocalFree,[buffer]
.done:
  ret
endp

; A single-line edit treats Enter as an action instead of inserting a line break.
proc hiasm_edit_enter window,msg,wparam,lparam,subclass,handler
  cmp edx,WM_CHAR
  jne .other_message
  cmp r8d,VK_RETURN
  jne .default
  fastcall hiasm_emit_text,rcx,[handler]
  xor eax,eax
  ret
.other_message:
  cmp edx,WM_NCDESTROY
  jne .default
  mov [window],rcx
  mov [msg],rdx
  mov [wparam],r8
  mov [lparam],r9
  invoke RemoveWindowSubclass,[window],hiasm_edit_enter,1
  invoke DefSubclassProc,[window],dword [msg],[wparam],[lparam]
  ret
.default:
  invoke DefSubclassProc,rcx,edx,r8,r9
  ret
endp

; Nested controls send notifications and color requests to their immediate parent.
proc hiasm_panel_notifications window,msg,wparam,lparam,subclass,form
  cmp edx,WM_COMMAND
  je .forward
  cmp edx,WM_CTLCOLOREDIT
  jb .default
  cmp edx,WM_CTLCOLORSTATIC
  ja .default
.forward:
  invoke SendMessageW,[form],edx,r8,r9
  ret
.default:
  invoke DefSubclassProc,rcx,edx,r8,r9
  ret
endp

; WM_SETTEXT only reports EN_CHANGE for some controls. Block the native
; notification during an edit and dispatch one event for an effective change.
proc hiasm_set_text window,text,handler
  local previous:QWORD, result:DWORD
  mov [window],rcx
  mov [text],rdx
  mov [handler],r8
  cmp r8,0
  je .set
  fastcall hiasm_window_text,[window]
  test rax,rax
  jz .set
  mov [previous],rax
  invoke lstrcmpW,[previous],[text]
  mov [result],eax
  invoke LocalFree,[previous]
  cmp [result],0
  je .done
.set:
  mov rax,[window]
  xchg rax,[hiasm_text_locked]
  mov [previous],rax
  invoke SetWindowTextW,[window],[text]
  mov [result],eax
  mov rax,[previous]
  mov [hiasm_text_locked],rax
  cmp [result],0
  je .done
  invoke InvalidateRect,[window],0,1
  cmp [handler],0
  je .done
  fastcall hiasm_emit_text,[window],[handler]
.done:
  ret
endp

proc hiasm_combo_text window,text,selectOnly
  mov [window],rcx
  mov [text],rdx
  mov [selectOnly],r8
  invoke GetWindowLongPtrW,[window],-16 ; GWL_STYLE
  and eax,3
  cmp eax,CBS_DROPDOWNLIST
  je .select
  cmp [selectOnly],0
  jne .select
  fastcall hiasm_set_text,[window],[text],0
  ret
.select:
  invoke SendMessageW,[window],CB_FINDSTRINGEXACT,-1,[text]
  cmp eax,-1
  je .done
  invoke SendMessageW,[window],CB_SETCURSEL,eax,0
  invoke InvalidateRect,[window],0,1
.done:
  ret
endp
end macro
