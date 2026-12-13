Element Counter

Vars
  Self#.FMin   dd ?
  Self#.FMax   dd ?
  Self#.FCount dd ?

Create
  mov [Self#.FMin],Self#.prop.Min
  mov [Self#.FMax],Self#.prop.Max
  mov [Self#.FCount],Self#.prop.Default

PointWork doNext
  if Self#.prop.Type eq 0
    add [Self#.FCount],Self#.prop.Step
    mov eax,[Self#.FCount]
    cmp eax,[Self#.FMax]
    jle @f
    mov eax,[Self#.FMin]
    mov [Self#.FCount],eax
  else
    sub [Self#.FCount],Self#.prop.Step
    mov eax,[Self#.FCount]
    cmp eax,[Self#.FMin]
    jge @f
    mov eax,[Self#.FMax]
    mov [Self#.FCount],eax
  end if
 @@:
  Self#.onNext eax,data_int
EndPoint

PointWork doPrev
  if Self#.prop.Type eq 0
    sub [Self#.FCount],Self#.prop.Step
    mov eax,[Self#.FCount]
    cmp eax,[Self#.FMin]
    jge @f
    mov eax,[Self#.FMax]
    mov [Self#.FCount],eax
  else
    add [Self#.FCount],Self#.prop.Step
    mov eax,[Self#.FCount]
    cmp eax,[Self#.FMax]
    jle @f
    mov eax,[Self#.FMin]
    mov [Self#.FCount],eax
  end if
 @@:
  Self#.onNext eax,data_int
EndPoint

PointWork doReset
  mov [Self#.FCount],Self#.prop.Default
EndPoint

PointWork doMin
  \local res
  ReadInt res,data,data.type,Self#.Min,0
  mov_ex [Self#.FMin],res
EndPoint

PointWork doMax
  \local res
  ReadInt res,data,data.type,Self#.Max,0
  mov_ex [Self#.FMax],res
EndPoint

PointWork doValue
  \local res
  ToInteger res,data,data.type
  mov_ex [Self#.FCount],res
EndPoint

PointVar Count,data_int
  result equ [Self#.FCount]
EndPoint

EndElement
