Element StrCase

PointWork doModify
  \local s
  push 0
  ReadStr s,data,data.type,Self#.Str,0
  mov_ex eax,s
  mov edx,esp
  call __strpcopy
  mov eax,dword [esp]
  if Self#.prop.Type eq Upper
    invoke CharUpperBuff,eax,[eax-4]
  else
    invoke CharLowerBuff,eax,[eax-4]
  end if
  mov eax,dword [esp]
  Self#.onModify eax,data_str
  mov edx,esp
  call __strclear
  pop eax
EndPoint

EndElement
