Element GroupBox

BaseElements
  include 'Win.inc'
EndBase

Create
  mov [Self#.Border],04041204h
  NewControl Self,Parent,button_class,Self#.prop.Caption,WS_CLIPCHILDREN+BS_GROUPBOX

PostInit
  stdcall AlignChildWindows,[Self#.hwnd]

EndElement
