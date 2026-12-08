# План реализации элементов пакета «Приложение на C++»

Файл создан из `packs/cpp/elements.sql` командой `python tools/cpp_elements_plan.py`; правьте не его, а `packs/cpp/elements.sql`. Таблица `planned_elements` хранит имена, описания, группу и имя файла иконки (`packs/cpp/icon`). Палитра её не читает.

Группа WinCE не переносится: её элементы и иконки удалены. Частичные аналоги Delphi перечислены в `tools/audit_delphi_migration.py` (таблица PARTIAL) и в `MARKDOWN/DELPHI_MIGRATION.md`.

Реализовано элементов: 667; в плане: 189; из них с иконкой 162, без иконки 27.

## Итог по группам

| Группа | Реализовано | В плане |
|---|---:|---:|
| Widgets | 132 | 0 |
| Controls | 17 | 0 |
| Graphics | 77 | 0 |
| Windows | 34 | 0 |
| System | 54 | 0 |
| Media | 27 | 12 |
| Internet | 35 | 13 |
| DataBase | 23 | 0 |
| Strings | 26 | 0 |
| Files | 45 | 0 |
| Logical | 11 | 0 |
| Arrays | 13 | 0 |
| Tools | 56 | 0 |
| Helpers | 18 | 0 |
| Special | 11 | 0 |
| RTCG | 31 | 0 |
| Core | 39 | 11 |
| (скрытая группа) | 18 | 30 |
| Cables | 0 | 8 |
| GameEngine | 0 | 11 |
| KernelChip | 0 | 9 |
| MultiThread | 0 | 16 |
| OpenGL | 0 | 48 |
| Type | 0 | 16 |
| WinCE | 0 | 15 |

## Только среда

В готовой программе не имеют смысла; остаются в плане, пока не решено, как проверять их в Core.

| Элемент | Описание | Иконка |
|---|---|---|
| `hcAddElement` | Вставка элемента |  |
| `hcCommanHandler` | Обработчик команд |  |
| `hcCommander` | Вызов команд |  |
| `hcConnectElement` | Соединение точек элементов |  |
| `hcMoveElement` | Перемещение элемента |  |
| `hcSDKEvents` | События схемы |  |

## Все элементы в плане

### Media (12)

| Элемент | Описание | Иконка |
|---|---|---|
| `BASS_ChannelEnumTags` | Получение тегов | BASS_ChannelEnumTags.ico |
| `BASS_ChannelFX_Eq` | Эквалайзер | BASS_ChannelFX_Eq.ico |
| `BASS_ChannelVisibleOcilloScope` | Визуализация канала | BASS_ChannelVisibleOcilloScope.ico |
| `BASS_ChannelVisibleSpectrum` | Визуализация канала | BASS_ChannelVisibleSpectrum.ico |
| `BASS_InputControl` | Управление устройством ввода | BASS_InputControl.ico |
| `BASS_MusicLoad` | Загрузка музыки форматов MO3/IT/XM/S3M/MTM/MOD/UMX | BASS_MusicLoad.ico |
| `BASS_RecordCenter` | Центр звукозаписи | BASS_RecordCenter.ico |
| `BASS_RecordDevices` | Устройства записи | BASS_RecordDevices.ico |
| `BASS_RecordInput` | Уствойство ввода | BASS_RecordInput.ico |
| `BASS_RecordStart` | Управление записью | BASS_RecordStart.ico |
| `BASS_StreamCreate` | Потоковый звук | BASS_StreamCreate.ico |
| `BASS_StreamCreateURL` | Создание потока по URL | BASS_StreamCreateURL.ico |

### Internet (13)

| Элемент | Описание | Иконка |
|---|---|---|
| `MRA_Authorize` | Авторизация Mail.ru агента | MRA_Authorize.ico |
| `MRA_Base` | Mail.ru agent | MRA_Base.ico |
| `MRA_ChangeStatus` | Смена статуса | MRA_ChangeStatus.ico |
| `MRA_ContactAdd` | Добавление контакта | MRA_ContactAdd.ico |
| `MRA_ContactDelete` | Удаление контакта | MRA_ContactDelete.ico |
| `MRA_Contacts` | Контакты Mail.ru агента | MRA_Contacts.ico |
| `MRA_GroupAdd` | Добавление группы | MRA_GroupAdd.ico |
| `MRA_GroupDelete` | Удаление группы | MRA_GroupDelete.ico |
| `MRA_Groups` | Группы Mail.ru агента | MRA_Groups.ico |
| `MRA_MessageReciever` | Сообщения от Mail.ru агента | MRA_MessageReciever.ico |
| `MRA_Messages` | Сообщения Mail.ru agent | MRA_Messages.ico |
| `MRA_NewMail` | Нотификация о приходе почты | MRA_NewMail.ico |
| `MRA_SendSMS` | Отправка SMS | MRA_SendSMS.ico |

### Core (11)

| Элемент | Описание | Иконка |
|---|---|---|
| `hcAddElement` | Вставка элемента | — |
| `hcButton` | Кнопка | — |
| `hcCommanHandler` | Обработчик команд | — |
| `hcCommander` | Вызов команд | — |
| `hcConnectElement` | Соединение точек элементов | — |
| `hcKeyHandler` | Обработчик клавиатуры | — |
| `hcListBox` | Список строк | — |
| `hcMouseHandler` | Обработчик мыши | — |
| `hcMoveElement` | Перемещение элемента | — |
| `hcSDKEvents` | События схемы | — |
| `hcVisualText` | Вставка текста | — |

### (скрытая группа) (30)

| Элемент | Описание | Иконка |
|---|---|---|
| `BASS_CD` | Управление CDROM | BASS_CD.ico |
| `BASS_ChlAttributes` | Параметры канала | BASS_ChlAttributes.ico |
| `BASS_ChlControl` | Управление каналами | BASS_ChlControl.ico |
| `BASS_ChlFX` | Эффекты | BASS_ChlFX.ico |
| `BASS_ChlFormat` | Формат позиции проигрывания | BASS_ChlFormat.ico |
| `BASS_ChlPosition` | Позиция проигрывания | BASS_ChlPosition.ico |
| `BASS_ChlState` | Состояние канала | BASS_ChlState.ico |
| `BASS_ChlVisibleOcilloScope` | Визуализация канала | BASS_ChlVisibleOcilloScope.ico |
| `BASS_ChlVisibleSpectrum` | Визуализация канала | BASS_ChlVisibleSpectrum.ico |
| `BASS_Global` | Общая настройка | BASS_Global.ico |
| `BASS_MusicFile` | Загрузка MO3/IT/XM/S3M/MTM/MOD/UMX | BASS_MusicFile.ico |
| `BASS_MusicPlayer` | Проигрыватель музыки | BASS_MusicPlayer.ico |
| `BASS_Record` | Запись звука | BASS_Record.ico |
| `BASS_SmpFile` | Загрузка MP3,WAV,OGG | BASS_SmpFile.ico |
| `BASS_SmpPlayer` | Проигрыватель семплов | BASS_SmpPlayer.ico |
| `BASS_StreamFile` | Поточный звук | BASS_StreamFile.ico |
| `BASS_StreamPlayer` | Проигрыватель потока | BASS_StreamPlayer.ico |
| `BASS_StreamSound` | Потоковый звук | BASS_StreamSound.ico |
| `CPL` | Панель Управления | CPL.ico |
| `Context` | Расширение Explorer | Context.ico |
| `CustomCode` | Вставка текста скрипта FTCG | CustomCode.ico |
| `DLL` | DLL | DLL.ico |
| `ImageLoader` | Загрузка и отрисовка изображений | ImageLoader.ico |
| `MRA_Wire` | Транслятор интерфейса Mail.ru агента между контейнерами | — |
| `NET` | Активность NET | NET.ico |
| `NTService` | Сервис NT | NTService.ico |
| `TCP_Connection` | TCP клиент | TCP_Connection.ico |
| `VisualInline` | Вставка кода | VisualInline.ico |
| `VisualText` | Вставка текста | VisualText.ico |
| `hiPlugs` | Плагины в HiAsm | hiPlugs.ico |

### Cables (8)

| Элемент | Описание | Иконка |
|---|---|---|
| `CableData` | Объединяет потоки в кабель | CableData.ico |
| `CableDataNamed` | Объединяет потоки в кабель | CableDataNamed.ico |
| `CableEvent` | Выводит потоки из кабеля | CableEvent.ico |
| `CableEventNamed` | Выводит потоки из кабеля | CableEventNamed.ico |
| `CableVar` | Доступ к отдельным потокам в кабеле | CableVar.ico |
| `CableVarNamed` | Доступ к отдельным потокам в кабеле | CableVarNamed.ico |
| `CableWork` | Объединяет потоки в кабель | CableWork.ico |
| `CableWorkNamed` | Объединяет потоки в кабель | CableWorkNamed.ico |

### GameEngine (11)

| Элемент | Описание | Иконка |
|---|---|---|
| `GE_Background` | Фон игрового пространства | GE_Background.ico |
| `GE_GameTick` | Счетчик тиков | GE_GameTick.ico |
| `GE_GridSpace` | Клетчатое поле | GE_GridSpace.ico |
| `GE_Scene` | Сцена | GE_Scene.ico |
| `GE_Sprite` | Спрайт | GE_Sprite.ico |
| `GE_SpriteAnimation` | Анимация спрайта | GE_SpriteAnimation.ico |
| `GE_SpriteArray` | Массив спрайтов | GE_SpriteArray.ico |
| `GE_SpriteCollection` | Коллекция скинов | GE_SpriteCollection.ico |
| `GE_SpriteHit` | Столкновение спрайтов | GE_SpriteHit.ico |
| `GE_SpriteMove` | Перемещение спрайта | GE_SpriteMove.ico |
| `GE_SpritePosition` | Позиция спрайта | GE_SpritePosition.ico |

### KernelChip (9)

| Элемент | Описание | Иконка |
|---|---|---|
| `KE_ADC` | Значение АЦП | KE_ADC.ico |
| `KE_Connect` | Соединение с устройством | KE_Connect.ico |
| `KE_DetectDevices` | Поиск устройств KernelChip | KE_DetectDevices.ico |
| `KE_LineDirection` | Направление линии | KE_LineDirection.ico |
| `KE_LineState` | Статус линий ввода/вывода | KE_LineState.ico |
| `KE_ReadLine` | Чтение значения | KE_ReadLine.ico |
| `KE_Reset` | Сброс параметров устройства | KE_Reset.ico |
| `KE_SerialNumber` | Серийный номер | KE_SerialNumber.ico |
| `KE_WriteLine` | Запись значения | KE_WriteLine.ico |

### MultiThread (16)

| Элемент | Описание | Иконка |
|---|---|---|
| `MT_Add` | Добавление элемента | MT_Add.ico |
| `MT_AddData` | Добавляет данных в МТ | MT_AddData.ico |
| `MT_Array` | MT массив | MT_Array.ico |
| `MT_ChanelToIndex` | Упаковывает несколько каналов в один | MT_ChanelToIndex.ico |
| `MT_Enum` | Перебор данных MT | MT_Enum.ico |
| `MT_Get` | Чтение данных | MT_Get.ico |
| `MT_IndexToChanel` | Распаковывает один канал в несколько | MT_IndexToChanel.ico |
| `MT_MTArray` | Массив MT-потоков | MT_MTArray.ico |
| `MT_MTArrayEnum` | Перебор всех элементов массива MT-потоков | MT_MTArrayEnum.ico |
| `MT_MTArrayRW` | Запись и чтение из массива MT-потоков | MT_MTArrayRW.ico |
| `MT_Memory` | Сохранение потока | MT_Memory.ico |
| `MT_MultiData` | Разложение MT-потока на элементы | MT_MultiData.ico |
| `MT_MultiMem` | Запоминает данные из MT | MT_MultiMem.ico |
| `MT_Part` | Разбиение многомерного потока | MT_Part.ico |
| `MT_Stack` | MT-стек | MT_Stack.ico |
| `MT_String` | MT строка | MT_String.ico |

### OpenGL (48)

| Элемент | Описание | Иконка |
|---|---|---|
| `GL_BindTexture` | Вызов текстурного списка | GL_BindTexture.ico |
| `GL_BlendFunc` | Смешивание значений цвета в формате RGBA | GL_BlendFunc.ico |
| `GL_CallList` | Вызов дисплейного списка | GL_CallList.ico |
| `GL_ClipPlane` | Отсечение объектов плоскостями | GL_ClipPlane.ico |
| `GL_Color` | Цвет вершин | GL_Color.ico |
| `GL_Cube` | Куб | GL_Cube.ico |
| `GL_Cube2` | Паралеллепипед | GL_Cube2.ico |
| `GL_CullFace` | Отсечение сторон | GL_CullFace.ico |
| `GL_Cylinder` | Цилиндр | GL_Cylinder.ico |
| `GL_Disk` | Диск | GL_Disk.ico |
| `GL_Dodecahedron` | Додекаэдр | GL_Dodecahedron.ico |
| `GL_FlyHandler` | Симулятор полета | GL_FlyHandler.ico |
| `GL_Fog` | Туман | GL_Fog.ico |
| `GL_GTools` | Графический инструментарий | GL_GTools.ico |
| `GL_GenTextures` | Текстура с применением mipmap уровней | GL_GenTextures.ico |
| `GL_GenTexturesTga` | Текстура с применением mipmap уровней (Loads 24 and 32bpp TGA textures) | GL_GenTexturesTga.ico |
| `GL_GluTools` | Настройки GLU расширения | Gl_GluTools.ico |
| `GL_Light` | Источник света | GL_Light.ico |
| `GL_Main` | GL main | GL_Main.ico |
| `GL_Material` | Св-ва материала | GL_Material.ico |
| `GL_Normal` | Нормаль к поверхности | Gl_Normal.ico |
| `GL_Options` | Настройки вывода | GL_Options.ico |
| `GL_PartialDisk` | Часть диска | GL_PartialDisk.ico |
| `GL_Perspective` | Перспектива | GL_Perspective.ico |
| `GL_Plane` | Плоскость | GL_PLane.ico |
| `GL_Point3D` | Точка (X,Y,Z) | GL_Point3D.ico |
| `GL_PolygonMode` | Режим вывода полигонов | GL_PolygonMode.ico |
| `GL_PrimSizes` | Размеры примитивов | GL_PrimSizes.ico |
| `GL_Rotate` | Поворот | GL_Rotate.ico |
| `GL_Scissor` | Прямоугольник отсечения | GL_Scissor.ico |
| `GL_Sphere` | Сфера | GL_Sphere.ico |
| `GL_StencilFunc` | Функция трафарета | GL_StencilFunc.ico |
| `GL_StencilOp` | Операция трафарета | GL_StencilOp.ico |
| `GL_Teapot` | Чайник | GL_Teapot.ico |
| `GL_TexEnvMode` | Режим наложения текстур | GL_TexEnvMode.ico |
| `GL_Texture` | Текстура | GL_Texture.ico |
| `GL_Torus` | Тор | GL_Torus.ico |
| `GL_Vertex3D` | Вершина | Gl_Vertex3D.ico |
| `GL_VertexTexture` | Натягивание текстур | GL_VertexTexture.ico |
| `Gl_Axis` | Оси | Gl_Axis.ico |
| `Gl_Begin` | Начало блока точек | GL_Begin.ico |
| `Gl_BeginList` | Начало дисплейного списка | GL_BeginList.ico |
| `Gl_End` | Конец блока точек | GL_End.ico |
| `Gl_EndList` | Конец дисплейного списка | GL_EndList.ico |
| `Gl_Particles` | Частицы | Gl_Particles.ico |
| `Gl_Scale` | Масштаб | GL_Scale.ico |
| `Gl_Text` | Текст | GL_Text.ico |
| `Gl_Translate` | Перенос | Gl_Translate.ico |

### Type (16)

| Элемент | Описание | Иконка |
|---|---|---|
| `Type_Add` | Добавляет переменные в тип | Type_Add.ico |
| `Type_Array` | Работа с типом как с массивом | Type_Array.ico |
| `Type_Combine` | Объединение типов | Type_Combine.ico |
| `Type_Create` | Создает новый тип | Type_Create.ico |
| `Type_CreateFromList` | Создание типа | Type_CreateFromList.ico |
| `Type_Delete` | Удаляет переменные из типа | Type_Delete.ico |
| `Type_FastCreate` | Создание быстрого типа | Type_FastCreate.ico |
| `Type_FastMem` | Быстрый доступ к типу | Type_FastMem.ico |
| `Type_If` | Сравнение типов | Type_If.ico |
| `Type_Load` | Загрузка типа | Type_Load.ico |
| `Type_MultiData` | Раскладывает переменные в поток | Type_MultiData.ico |
| `Type_MultiMem` | Извлекает значения из типа | Type_MultiMem.ico |
| `Type_RW` | Чтение\запись переменных | Type_RW.ico |
| `Type_Save` | Сохранение типа | Type_Save.ico |
| `Type_Set` | Изменяет значение переменных | Type_Set.ico |
| `Type_TypeMemory` | Содержит тип в памяти | Type_TypeMemory.ico |

### WinCE (15)

| Элемент | Описание | Иконка |
|---|---|---|
| `CeCallDLL` | Вызов функций из DLL | — |
| `CeDeviceInfo` | Некоторая информация об устройстве | — |
| `CeDir` | Путь к некоторым папкам | — |
| `CeDirTools` | Операции с папками | — |
| `CeDiskSpace` | Информация о дисковом пространстве | — |
| `CeFileAttributes` | Аттрибуты файла/папки | — |
| `CeFileSearch` | Пoиcк файлов | — |
| `CeFileStream` | Пoтoк данных файла | — |
| `CeFileTools` | Операции с фaйлaми | — |
| `CeInit` | Соединение с ActiveSync | — |
| `CeMemoryStatus` | Информация о памяти устройства | — |
| `CeNotify` | Сигнал о подключении устройств к ActiveSync | — |
| `CeOSVersion` | Информация о версии ОС | — |
| `CeRegistry` | Работа с реестром | — |
| `CeWinExec` | Запуск программ | — |

