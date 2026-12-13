Element ODialog

BaseElements
  include 'OSDialog.inc'
EndBase

GlobalConst
  ODialog.Dialog equ GetOpenFileName

Create
  OPENFILENAME.Init Self,OFN_FILEMUSTEXIST or OFN_HIDEREADONLY or OFN_EXPLORER

EndElement
