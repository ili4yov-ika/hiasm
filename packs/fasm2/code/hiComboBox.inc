Element ComboBox

BaseElements
  include 'WinList.inc'
EndBase

GlobalConst
  ClassName#.ERR          equ CB_ERR
  ClassName#.ADDSTRING    equ CB_ADDSTRING
  ClassName#.DELETESTRING equ CB_DELETESTRING
  ClassName#.GETCOUNT     equ CB_GETCOUNT
  ClassName#.GETCURSEL    equ CB_GETCURSEL
  ClassName#.GETTEXT      equ CB_GETLBTEXT
  ClassName#.GETTEXTLEN   equ CB_GETLBTEXTLEN
  ClassName#.INSERTSTRING equ CB_INSERTSTRING
  ClassName#.RESETCONTENT equ CB_RESETCONTENT
  ClassName#.SELECTSTRING equ CB_SELECTSTRING
  ClassName#.SETCURSEL    equ CB_SETCURSEL
  ClassName#.DlgDir       equ DlgDirListComboBox

Create
  if Self#.prop.Style = 0
    ws = CBS_SIMPLE
  else if Self#.prop.Style = 1
    ws = CBS_DROPDOWN
  else if Self#.prop.Style = 2
    ws = CBS_DROPDOWNLIST
  end if

  NewControl Self,Parent,combobox_class,0,ws+WS_VSCROLL
  WinList.Init ClassName,Self

EndElement
