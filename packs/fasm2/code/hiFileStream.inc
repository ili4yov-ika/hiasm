Element FileStream

GlobalConst
  implements_IStream ClassName

LocalConst
  if Self#.prop.Mode eq 0
    Self#.mode = GENERIC_READ
    Self#.openMode = OPEN_EXISTING
  else if Self#.prop.Mode eq 1
    Self#.mode = GENERIC_WRITE
    Self#.openMode = CREATE_ALWAYS
  else
    Self#.mode = GENERIC_READ or GENERIC_WRITE
    Self#.openMode = OPEN_ALWAYS
  end if

Vars
  Self#.IStrm  dd ?
  Self#.bPos   dd ?
  Self#.ePos   dd ?
  Self#.hFile  dd ?
  Self#.fPos   dd ?
  Self#.fLen   dd ?
  Self#.bDirty dd ?
  Self#.Buffer rb 400h

GlobalProc

  proc ClassName#.IStream.Seek self,offset,origin
    push esi
    mov esi,[self]
    cmp byte [origin],2
    jne @f
    mov eax,[pFileStream.fLen]
    add eax,[offset]
    jmp .ok1
 @@:cmp byte [origin],1
    jne @f
    mov eax,[pFileStream.fPos]
    add eax,[pFileStream.bPos]
    add eax,[offset]
    jmp .ok1
 @@:mov eax,[offset]
  .ok1:
    mov ecx,eax
    and ecx,3FFh
    mov [pFileStream.bPos],ecx
    mov [pFileStream.ePos],ecx
    and eax,-400h
    cmp eax,[pFileStream.fPos]
    je .oke
    test byte [pFileStream.bDirty],1
    je .ok2
    push eax
    invoke SetFilePointer,[pFileStream.hFile],[pFileStream.fPos],0,0
    lea eax,[pFileStream.Buffer]
    lea ecx,[pFileStream.ePos]
    invoke WriteFile,[pFileStream.hFile],eax,[ecx],ecx,0
    mov eax,[pFileStream.ePos]
    add eax,[pFileStream.fPos]
    cmp eax,[pFileStream.fLen]
    jbe @f
    mov [pFileStream.fLen],eax
 @@:xor eax,eax
    mov [pFileStream.bDirty],eax
    pop eax
  .ok2:
    mov [pFileStream.fPos],eax
    invoke SetFilePointer,[pFileStream.hFile],eax,0,0
    lea eax,[pFileStream.Buffer]
    lea ecx,[pFileStream.ePos]
    invoke ReadFile,[pFileStream.hFile],eax,400h,ecx,0
  .oke:
    pop esi
    ret
  endp

  proc ClassName#.IStream.GetSize self
    push esi
    mov esi,[self]
    mov eax,[pFileStream.fLen]
    pop esi
    ret
  endp

  proc ClassName#.IStream.SetSize self,size
    push esi
    mov esi,[self]
    invoke SetFilePointer,[pFileStream.hFile],[size],0,0
    invoke SetEndOfFile,[pFileStream.hFile]
    pop esi
    ret
  endp

  proc ClassName#.IStream.Read self,buf,len
    push esi
    mov esi,[self]
    mov eax,[pFileStream.fLen]
    sub eax,[pFileStream.fPos]
    jbe .exit
    sub eax,[pFileStream.bPos]
    jbe .exit
    cmp eax,[len]
    jae @f
    mov [len],eax
 @@:mov eax,400h
    sub eax,[pFileStream.bPos]
    jbe .nodata
    cmp eax,[len]
    jbe @f
    mov eax,[len]
 @@:push eax
    mov ecx,eax
    lea edx,[pFileStream.Buffer]
    add edx,[pFileStream.bPos]
    mov eax,[buf]
    call __memcpy
    pop eax
    add [pFileStream.bPos],eax
    add [buf],eax
    sub [len],eax
    je .exit
  .nodata:
    cmp [len],400h
    jb .ok1
    mov eax,[buf]
    mov edx,[len]
    and edx,-400h
    lea ecx,[pFileStream.ePos]
    invoke ReadFile,[pFileStream.hFile],eax,edx,ecx,0
    mov eax,[pFileStream.ePos]
    add [pFileStream.fPos],eax
    add [buf],eax
    sub [len],eax
  .ok1:
    xor eax,eax
    mov [pFileStream.ePos],eax
    lea eax,[pFileStream.Buffer]
    lea ecx,[pFileStream.ePos]
    invoke ReadFile,[pFileStream.hFile],eax,400h,ecx,0
    mov ecx,[len]
    mov [pFileStream.bPos],ecx
    lea edx,[pFileStream.Buffer]
    mov eax,[buf]
    call __memcpy
  .exit:
    pop esi
    ret
  endp

  proc ClassName#.IStream.Write self,buf,len
    push esi
    mov esi,[self]
    mov eax,400h
    sub eax,[pFileStream.bPos]
    cmp eax,[len]
    jbe @f
    mov eax,[len]
 @@:push eax
    mov ecx,eax
    lea eax,[pFileStream.Buffer]
    add eax,[pFileStream.bPos]
    mov edx,[buf]
    call __memcpy
    pop eax
    add [pFileStream.bPos],eax
    add [buf],eax
    sub [len],eax
    mov eax,[pFileStream.bPos]
    cmp eax,[pFileStream.ePos]
    jb @f
    mov [pFileStream.ePos],eax
 @@:cmp eax,400h
    jb .exit
    invoke SetFilePointer,[pFileStream.hFile],[pFileStream.fPos],0,0
    lea eax,[pFileStream.Buffer]
    lea ecx,[pFileStream.ePos]
    invoke WriteFile,[pFileStream.hFile],eax,[ecx],ecx,0
    add [pFileStream.fPos],400h
    cmp [len],400h
    jb .ok1
    mov eax,[buf]
    mov edx,[len]
    and edx,-400h
    lea ecx,[pFileStream.ePos]
    invoke WriteFile,[pFileStream.hFile],eax,edx,ecx,0
    mov eax,[pFileStream.ePos]
    add [pFileStream.fPos],eax
    add [buf],eax
    sub [len],eax
    mov eax,[pFileStream.fPos]
    cmp eax,[pFileStream.fLen]
    jb @f
    mov [pFileStream.fLen],eax
  .ok1:
    xor eax,eax
    mov [pFileStream.ePos],eax
    mov eax,[pFileStream.fPos]
    cmp eax,[pFileStream.fLen]
    jae @f
    lea eax,[pFileStream.Buffer]
    lea ecx,[pFileStream.ePos]
    invoke ReadFile,[pFileStream.hFile],eax,400h,ecx,0
 @@:mov ecx,[len]
    mov [pFileStream.bPos],ecx
    xor eax,eax
    or ecx,ecx
    je .exit2
    lea eax,[pFileStream.Buffer]
    mov edx,[buf]
    call __memcpy
    mov eax,[pFileStream.bPos]
    cmp eax,[pFileStream.ePos]
    jb .exit
    mov [pFileStream.ePos],eax
  .exit:
    mov eax,1
  .exit2:
    mov [pFileStream.bDirty],eax
    mov eax,[pFileStream.fPos]
    add eax,[pFileStream.ePos]
    cmp eax,[pFileStream.fLen]
    jbe @f
    mov [pFileStream.fLen],eax
 @@:pop esi
    ret
  endp

  proc ClassName#.IStream.Close self
    push esi
    mov esi,[self]
    cmp [pFileStream.hFile],0
    je .exit
    test byte [pFileStream.bDirty],1
    je @f
    invoke SetFilePointer,[pFileStream.hFile],[pFileStream.fPos],0,0
    lea eax,[pFileStream.Buffer]
    lea ecx,[pFileStream.ePos]
    invoke WriteFile,[pFileStream.hFile],eax,[ecx],ecx,0
 @@:invoke CloseHandle,[pFileStream.hFile]
  .exit:
    xor eax,eax
    mov [pFileStream.bPos],eax
    mov [pFileStream.ePos],eax
    mov [pFileStream.hFile],eax
    mov [pFileStream.fPos],eax
    mov [pFileStream.fLen],eax
    mov [pFileStream.bDirty],eax
    pop esi
    ret
  endp

Create
  mov [Self#.IStrm],ClassName#.IStream
  xor eax,eax
  mov [Self#.bPos],eax
  mov [Self#.ePos],eax
  mov [Self#.hFile],eax
  mov [Self#.fPos],eax
  mov [Self#.fLen],eax
  mov [Self#.bDirty],eax

PointWork doOpen
  \local fname
  lea eax,[Self#.IStrm]
  stdcall ClassName#.IStream.Close,eax
  ReadStr fname,data,data.type,Self#.FileName,Self#.prop.FileName
  invoke CreateFile,fname,Self#.mode,FILE_SHARE_READ,0,Self#.openMode,FILE_ATTRIBUTE_NORMAL,0
  mov [Self#.hFile],eax
  invoke GetFileSize,eax,0
  mov [Self#.fLen],eax
  xor eax,eax
  mov [Self#.bPos],eax
  mov [Self#.ePos],eax
  mov [Self#.fPos],eax
  mov [Self#.bDirty],eax
  if ~ Self#.prop.Mode eq 1
    lea eax,[Self#.Buffer]
    lea ecx,[Self#.ePos]
    invoke ReadFile,[Self#.hFile],eax,400h,ecx,0
  end if
EndPoint

PointWork doClose
  lea eax,[Self#.IStrm]
  stdcall ClassName#.IStream.Close,eax
EndPoint

PointWork doPosition
  \local pos
  ReadInt pos,data,data.type,Self#.Position,0
  lea ecx,[Self#.IStrm]
  stdcall ClassName#.IStream.Seek,ecx,pos,0
EndPoint

PointWork doCopyFromStream
EndPoint

PointVar Stream,data_stream
  lea eax,[Self#.IStrm]
  result equ eax
EndPoint

PointVar Size,data_int
  result equ [Self#.fLen]
EndPoint

PointVar Position,data_int
  mov eax,[Self#.fPos]
  add eax,[Self#.bPos]
  result equ eax
EndPoint

EndElement
