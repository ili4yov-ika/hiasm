Element FormatStr

Vars
  Self#.Mask dd ?
  Self#.data dd ?

Create
  mov eax,Self#.prop.Mask
  lea edx,[Self#.Mask]
  call __strdupnoclear

DPointData Str
  \local res,next
  cmp al,Index
  jne next
  ReadStr res,data,data.type,Self#.Str#Index,0
  if Self#.prop.Mode eq 1
    mov_ex eax,res
    push eax
    call __strlen
    dec eax
    mov edx,eax
    pop eax
    mov ecx,esi
    add esi,edx
  else
    mov eax,res
    mov ecx,esi
  end if
  mov edx,esp
  call __strinsert
  jmp exit
next:
EndPoint

PointWork doString
  \local L1,L2,L3,L4,L9,sv.t
  DataSave data,data.type,[Self#.data],sv.t
  push esi
  push 0
  mov eax,[Self#.Mask]
  mov edx,esp
  call __strpcopy
  mov esi,1
L1:
  mov eax,dword [esp]
  cmp esi,[eax-4]
  jae L9
  mov edx,esi
  inc esi
  cmp byte [eax+esi-2],'%'
  jne L1
  cmp byte [eax+esi-1],'%'
  jne L2
  mov eax,esi
  mov ecx,1
  mov edx,esp
  call __strdelete
  jmp L1
L2:
  push edx
  add esi,eax
  xor eax,eax
  mov ecx,eax
  mov dl,10
L3:
  mov cl,byte [esi-1]
  sub cl,30h
  cmp cl,dl
  jae L4
  inc esi
  mul dl
  add eax,ecx
  jmp L3
L4:
  sub esi,dword [esp+4]
  xchg eax,dword [esp]
  mov ecx,esi
  mov esi,eax
  sub ecx,eax
  lea edx,dword [esp+4]
  call __strdelete
  pop eax
  Self#.CallData ,,[Self#.data],data.type,L1
  jmp L1
L9:
  mov eax,dword [esp]
  Self#.onFString eax,data_str
  mov edx,esp
  call __strclear
  pop eax esi
  DataClear [Self#.data],sv.t
EndPoint

PointWork doMask
  \local res
  ToString res,data,data.type
  mov eax,res
  lea edx,[Self#.Mask]
  call __strdup
EndPoint

EndElement
