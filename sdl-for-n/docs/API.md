# API SDL for N

Ниже `SDL2` обозначает бэкенд SDL2; замените на `SDL3` для второго бэкенда,
кроме явно указанных различий. Включайте только один бэкенд в executable.
Флаги, типы событий и scancode-метки — функции без аргументов:
`SDL2::Event::Type::KeyDown()`, а не поле или строка.

## Инициализация и ошибки

```text
Init(flags: u32) -> bool
Quit() -> void
Version() -> int
GetError() -> char*
ClearError() -> void
Hint::Set(name: char*, value: char*) -> bool
Memory::Allocate(size: usize) -> char*
Memory::Free(memory: char*) -> void
```

`Init` вызывает `SDL_SetMainReady` и нормализует результат к `bool`:
`true` означает успех и для SDL2, и для SDL3. Флаги объединяются через `|`:
`Init::Video()`, `Init::Events()`, `Init::Audio()`; только SDL2 имеет
`Init::Timer()`. Графические вызовы выполняйте в главном потоке.

`Version` кодирует версию как `major * 1000000 + minor * 1000 + patch`:
SDL2 2.32.4 → `2032004`, SDL3 3.2.20 → `3002020`.
`GetError` возвращает заимствованную строку последней ошибки SDL;
успешная функция не обязана очищать предыдущую ошибку.

## Окно

```text
Window::Create(title: char*, width: int, height: int, flags: u32) -> char*
Window::Destroy(window: char*) -> void
Window::ID(window: char*) -> u32
Window::Size(window: char*, width: int*, height: int*) -> bool
Window::SetSize(window: char*, width: int, height: int) -> bool
Window::SetTitle(window: char*, title: char*) -> bool
```

Для **SDL3** параметр `flags` имеет тип **u64**. `Window::Flag` содержит
`Fullscreen()`, `Hidden()`, `Borderless()`, `Resizable()`, `HighDPI()`,
`AlwaysOnTop()` с соответствующим нативным типом флагов.
SDL2 создаёт окно по центру экрана; SDL3 использует позиционирование SDL.

`Window::Show(window)` / `Hide(window)` возвращают `void` на SDL2 и `bool`
на SDL3. В SDL2 setters с нативным `void` проверяют базовую корректность
аргументов, но не могут сообщить нативный статус операции.

## 2D-рендер

```text
Render::Create(window: char*, vsync: bool) -> char*
Render::Destroy(renderer: char*) -> void
Render::Color(renderer: char*, red: u8, green: u8, blue: u8, alpha: u8) -> bool
Render::Clear(renderer: char*) -> bool
Render::Present(renderer: char*) -> bool
Render::Point(renderer: char*, x: f32, y: f32) -> bool
Render::Line(renderer: char*, x1: f32, y1: f32, x2: f32, y2: f32) -> bool
Render::Rect(renderer: char*, x: f32, y: f32, width: f32, height: f32) -> bool
Render::FillRect(renderer: char*, x: f32, y: f32, width: f32, height: f32) -> bool
```

Рекомендуемый порядок кадра: `Color` → `Clear` → команды рисования → `Present`.
При запросе недоступного VSync создание renderer может завершиться ошибкой;
используйте `false` для software/headless-проверок.
SDL2 `Present` проверяет renderer, но нативная функция возвращает `void`;
SDL3 сообщает настоящий `bool`-статус.

На границе FFI координаты имеют тип `f32`. Для вычислений в N можно
использовать `float`, как в `examples/sdl3_moving_box.n`; аргументы приводятся
к типу параметров при вызове.

## Текстуры

```text
Texture::FromBMP(renderer: char*, path: char*) -> char*
Texture::FromRGBA(renderer: char*, pixels: u8*, length: usize, width: int, height: int) -> char*
Texture::Destroy(texture: char*) -> void
Texture::Size(texture: char*, width: int*, height: int*) -> bool
Texture::Blend(texture: char*, enabled: bool) -> bool
Texture::Draw(renderer: char*, texture: char*, x: f32, y: f32, width: f32, height: f32) -> bool
Texture::Format::RGBA32() -> u32
```

`FromRGBA` копирует tightly-packed байты `R,G,B,A`; `length` измеряется
в **байтах** и должен быть не меньше `width * height * 4`.
Размеры должны быть положительными; переполнение нативного `int` pitch
отклоняется до вызова SDL. Буфер пикселей можно освободить после возврата.
В `Size` передайте оба выходных указателя.

`FromBMP` освобождает временную surface; возвращаемой текстурой владеет
вызывающий код. PNG/JPEG требуют отдельного API и здесь не загружаются.
`Draw` рисует всю текстуру в заданный destination-прямоугольник.

## События

```text
Event::Create() -> char*
Event::Destroy(event: char*) -> void
Event::Size() -> usize
Event::Clear(event: char*) -> void
Event::Type(event: char*) -> u32
Event::SetType(event: char*, kind: u32) -> void
Event::Timestamp(event: char*) -> u64
Event::Poll(event: char*) -> bool
Event::Wait(event: char*) -> bool
Event::WaitTimeout(event: char*, milliseconds: int) -> bool
Event::Push(event: char*) -> bool
Event::PushQuit() -> bool
Event::IsQuit(event: char*) -> bool
```

`Create` выделяет выровненный, обнулённый буфер через `SDL_malloc`:
**56 байт для SDL2**, **128 для SDL3**. Передавайте буфер своего бэкенда.
Не заменяйте его произвольным `char[]` без гарантии выравнивания.
`Destroy` освобождает память через тот же SDL allocator.

`Poll` неблокирующий: `true` означает полученное событие. Обрабатывайте
очередь циклом `while (Event::Poll(event))`. `Wait` блокируется,
`WaitTimeout` возвращает `false` и при таймауте, и при ошибке.
`Poll(null)`, `Wait(null)`, `WaitTimeout(null, ...)`, `Push(null)` возвращают
`false`, не извлекая событие. `SetType` сначала очищает весь буфер.

`IsQuit` распознаёт как общий quit, так и запрос закрытия окна.
Для нескольких окон дополнительно проверяйте `Event::Window::ID(event)`.

**Timestamp:** SDL2 — миллисекунды из 32-битного поля, расширенные до `u64`
(с исходным wraparound); SDL3 — 64-битные **наносекунды**.
Это не те же единицы, что `Time::Ticks` на SDL3.

### Типы событий

Оба бэкенда имеют `Event::Type::{Quit, KeyDown, KeyUp, TextInput,
MouseMotion, MouseButtonDown, MouseButtonUp, MouseWheel}()`.

Дополнительно:

- SDL2: `Event::Type::Window()`; subtype — `Event::Window::Kind(event)`.
  Нативный subtype закрытия окна равен 14.
- SDL3: `Event::Type::WindowResized()`, `WindowCloseRequested()` — отдельные
  типы событий, subtype отсутствует.

### Данные события

Вызывайте соответствующие getters **только после проверки типа события**:
это чтение полей нативного union, а не динамическая проверка типа.

| API | Результат / назначение |
| --- | --- |
| `Event::Key::Scancode(event)` | `int`, физическая клавиша |
| `Event::Key::Code(event)` | SDL2 `int`, SDL3 `u32`, keycode |
| `Event::Key::Modifiers(event)` | `u16`, битовая маска модификаторов |
| `Event::Key::Repeat(event)` | `bool`, повторное нажатие |
| `Event::Window::ID(event)` | `u32`, ID окна для window/key/text/mouse событий |
| `Event::Window::Width(event)`, `Height(event)` | `int`, размеры из window-resize события |
| `Event::Mouse::X(event)`, `Y(event)` | `f32`, позиция для motion/button |
| `Event::Mouse::DeltaX(event)`, `DeltaY(event)` | `f32`, относительное движение для motion |
| `Event::Mouse::Button(event)`, `Clicks(event)` | `u8`, номер кнопки / число кликов для button |
| `Event::Mouse::Buttons(event)` | `u32`, маска зажатых кнопок для motion |
| `Event::Wheel::X(event)`, `Y(event)` | `f32`, точное смещение прокрутки |
| `Event::Wheel::Flipped(event)` | `bool`, нативное flipped-направление |
| `Event::Text::Value(event)` | заимствованный UTF-8 `char*` для TextInput |

SDL2 mouse-координаты преобразуются из `int`; SDL3 хранит `float`.
Текст нужно обработать или скопировать до следующего poll/wait и до изменения
или освобождения event-буфера. Освобождать эту строку нельзя.

## Ввод

```text
Keyboard::Pressed(scancode: int) -> bool
Keyboard::ScancodeName(scancode: int) -> char*
Keyboard::KeyName(key: int) -> char*
Keyboard::StartTextInput(window: char*) -> bool
Keyboard::StopTextInput(window: char*) -> bool
Mouse::State(x: f32*, y: f32*) -> u32
```

На SDL3 `Keyboard::KeyName` принимает `u32`. Имена клавиш заимствованы у SDL.
`Pressed` проверяет границы scancode; состояние обновляется обработкой
событий. В SDL2 text input глобален: аргумент окна проверяется, но нативный
вызов не принимает окно; в SDL3 он привязан к указанному окну.

`Keyboard::Scancode::{A, D, S, W, Return, Escape, Space, Right, Left, Down, Up}()`
возвращают физические scancode. `Mouse::Button::{Left, Middle, Right}()` —
**номера** кнопок 1/2/3, не маски. `Mouse::State` возвращает нативную маску
`1 << (button - 1)` и записывает координаты через выходные указатели.

## Clipboard и время

```text
Clipboard::Set(text: char*) -> bool
Clipboard::Get() -> char*
Time::Delay(milliseconds: u32) -> void
Time::Ticks() -> u64
Time::Counter() -> u64
Time::Frequency() -> u64
```

Строка `Clipboard::Get` принадлежит вызывающему коду:
после использования нужен `Memory::Free`. При ошибке возможен `null`.
`Time::Ticks` измеряет **миллисекунды в обоих бэкендах**.
`Counter` — монотонный performance counter, `Frequency` — ticks в секунду;
они не измеряются в миллисекундах.

## Низкоуровневый слой

`SDL2::Raw` / `SDL3::Raw` содержат прямые `@extern`-объявления функций,
используемых библиотекой. Там сохранены нативные сигнатуры и соглашения
об успехе; они не взаимозаменяемы между версиями SDL.
`SDL::Detail` — внутренние функции чтения памяти и извлечения указателей,
не стабильный публичный API. Все binding- и helper-функции реализованы на N.
