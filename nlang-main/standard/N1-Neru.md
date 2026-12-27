<a id="neru-title"></a>
# N1 · Neru

**N language guide and compiler standard · nlang 0.0.5.0** · English edition

[Read in Russian](N1-Neru.RU.md)

N is a systems language. nlang compiles `.n` files to native code through LLVM.
Experimental features have limitations in version 0.0.5.0.

<a id="neru-contents"></a>
## Contents

- [N1 · Neru](#neru-title)
    - [Contents](#neru-contents)
    - [Primitive types and values](#neru-primitives)
        - [Source text and literals](#source)
        - [Scalar types](#scalar-types)
        - [Size and alignment](#neru-storage)
            - [Numeric representations](#neru-bits)
            - [Strings, buffers and length](#neru-string-storage)
        - [Variables and constants](#variables)
        - [Expressions and conversions](#expressions)
        - [Expression evaluation order](#neru-evaluation-order)
        - [Assignment and mutation](#neru-assignment-order)
        - [Integer operations](#neru-integer-semantics)
        - [Value conversions and conditions](#neru-conversion-semantics)
        - [Argumentation](#neru-argumentation)
    - [Functions](#neru-functions)
        - [Name lookup at a call](#neru-call-names)
        - [Overload resolution](#neru-overloads)
        - [Methods, initialization and operators](#neru-method-selection)
    - [Control flow](#neru-control-flow)
        - [Branches and loops](#branches)
        - [Guarded match](#match)
        - [Block execution order](#neru-control-order)
        - [Lambda expressions](#lambda)
    - [Arrays, pointers and user-defined types](#neru-data-types)
        - [Arrays and pointers](#arrays)
            - [Array initialization and copying](#neru-array-init)
            - [Nested arrays](#neru-array-shape)
            - [Array and pointer parameters](#neru-array-arguments)
            - [Pointers, references and offsets](#neru-pointers)
        - [Records, classes and objects](#records)
            - [Field layout](#neru-record-layout)
            - [Measuring a type](#neru-sizeof)
        - [Templates](#neru-templates)
    - [Lifetime and ownership](#neru-lifetime)
        - [Locals and parameters](#neru-local-lifetime)
        - [Object initialization and copies](#neru-init)
        - [Globals and save parameters](#neru-persistence)
        - [Dynamic storage and release](#neru-heap)
    - [Modules](#neru-modules)
    - [External calls and ABI](#neru-extern)
        - [Passing and returning records](#neru-extern-records)
        - [Variadic calls and printf](#neru-extern-varargs)
    - [Multithreading](#neru-threads)
        - [Shared storage and lifetime](#neru-thread-storage)
        - [Starting and joining workers](#neru-thread-creation)
        - [Ordering accesses to data](#neru-thread-order)
        - [Critical sections](#neru-thread-locks)
        - [Current thread and readiness status](#neru-thread-status)
        - [Two-thread example](#neru-thread-example)
    - [Worked example. Processing readings](#neru-example)
        - [From array to result](#neru-example-trace)
        - [Overload selection and output](#neru-example-output)
    - [Standard library](#stdlib)
        - [N Library · `nlib`](#stdlib-nlib)
        - [Basic N Library · `bsc`](#stdlib-bsc)
            - [Heap-backed values · `bsc/mem`](#stdlib-mem)
            - [Atomic operations · `bsc/atom`](#stdlib-atom)
            - [Mutual exclusion · `bsc/mutex`](#stdlib-mutex)
            - [Spaces and numeric views · `bsc/dim`](#stdlib-dim)
            - [Hashes and checksums · `bsc/hash`](#stdlib-hash)
            - [Pseudorandom generators · `bsc/rng`](#stdlib-rng)
            - [Algorithms · `bsc/alg`](#stdlib-alg)
            - [Experimental network module · `bsc/web`](#stdlib-web)
                - [HTTP, HTTP/3 and FTP](#stdlib-web-transfers)
                - [WebSocket](#stdlib-web-websocket)
                - [UDP](#stdlib-web-udp)
            - [String search · `bsc/str`](#stdlib-string-search)
            - [Numeric utilities · `bsc/math`](#stdlib-numeric)
            - [Stream status · `bsc/fs`](#stdlib-stream-status)
            - [Console details](#stdlib-console)
            - [Platform adapters](#stdlib-platforms)
    - [Build and run](#neru-build-and-run)
    - [Compiler](#neru-compiler)
    - [Plugins](#neru-plugins)
        - [Entry point and plugin descriptor](#neru-plugin-entry)
        - [Registration and callback signature](#neru-plugin-callback)
        - [Example handler for @answer](#neru-plugin-example)
        - [Building and loading a plugin](#neru-plugin-build)
    - [Diagnostics](#neru-diagnostics)
    - [FAQ](#neru-faq)

<a id="neru-primitives"></a>
## Primitive types and values

<a id="source"></a>
### Source text and literals

Write source files in UTF-8 with LF or CRLF. The compiler accepts a leading UTF-8 BOM. Identifiers can contain underscores and Unicode. Use `//` for line comments and `/- ... -/` for nestable block comments.

| Literal | Examples | Default type |
| --- | --- | --- |
| Integer | `42`, `0x2A`, `0b101010`, `0o52`, `1_000` | `int` or `i64` |
| Floating point | `3.25`, `1e-3` | `float` |
| Boolean | `true`, `false` | `bool` |
| Character | `'N'`, `'\0'` | `char` |
| String | `"Neru"`, `"two\nlines"` | `string` |
| Null address | `null` | Pointer value |

A decimal point requires a digit on each side. `1E+3` is a floating-point literal. Write `0.5` with a leading zero. In `-42` the sign is a unary operator. Integer literals up to 4294967295 use 32 bits. Larger magnitudes up to 18446744073709551615 use 64 bits. This permits `-9223372036854775808`. A leading zero alone leaves the base decimal. The compiler ignores underscores in digit groups, including repeated and trailing underscores. Prefer a single underscore between digits.

An identifier starts with an ASCII letter, underscore, or non-ASCII UTF-8 byte. Subsequent bytes may also be ASCII digits. The lexer accepts non-ASCII bytes without classifying Unicode characters. `null` is lexed as a name with a built-in null pointer value. Names are compared byte for byte without normalization. A variable named `null` hides the built-in value. In `a/-b` the lexer starts a comment. Write `a / -b` for division.

<a id="scalar-types"></a>
### Scalar types

| Type | Representation |
| --- | --- |
| `bool` | One logical bit, one byte in memory |
| `char` | One byte. A non-ASCII character literal yields the first byte of its UTF-8 encoding. |
| `i8`, `i16`, `i32`, `i64` | Signed integers of the stated bit widths. `int` is `i32`. |
| `u8`, `u16`, `u32`, `u64` | Unsigned integers of the stated bit widths |
| `isize`, `usize` | Signed and unsigned pointer-width integers, 64 bits on the supported targets |
| `f32` | 32-bit floating point |
| `f64`, `float`, `double`, `number` | 64-bit floating point. Prefer `f32` and `f64` at an FFI boundary. |

`string` represents a NUL-terminated byte string like `char*`. String literals use double quotes and can contain UTF-8. Indexing addresses a byte. `len(text)` counts bytes before the first NUL. Common escapes include `\n`, `\r`, `\t`, `\0`, `\\` and `\x1b`.

`\x` consumes up to two hexadecimal digits. `"\x4142"` gives `"A42"`. In `var s = "A\0B";`, `len(s)` is 1 and `s[2]` is 66. Separate occurrences of a literal may share an address. A character literal contributes its first decoded byte. The legacy empty character literal `''` denotes a space.

The lexical keywords are `dot var class stable unstable inline const object form namespace local oper private public return if else while for as break continue true false static instance later auto this save in match`. Most type names, including `int`, are identifiers with a built-in meaning in type positions.

The keyword `oper` declares an operation. Here `oper init()` sets the initial field value when `c` is created. The program exits with status 5. See [Methods, initialization and operators](#neru-method-selection) for initializer selection and operator overloading.

```n
class Counter {
    var value: int;
    oper init() { this.value = 5; };
};

dot main() -> sout {
    var c: Counter;
    return c.value;
};
```

<a id="neru-storage"></a>
### Size and alignment

An address identifies a byte of memory. Each byte holds 8 bits. Size is the number of bytes occupied by one value. Alignment constrains its starting address. For example, an `int` requires an address divisible by 4. Address 1000 meets this requirement and 1001 violates it.

The table gives sizes and alignments in bytes on the supported 64-bit x86-64 and AArch64 targets.

| Type | Size | Alignment |
| --- | ---: | ---: |
| `bool`, `char`, `i8`, `u8` | 1 | 1 |
| `i16`, `u16` | 2 | 2 |
| `int`, `i32`, `u32`, `ecode`, a `sout` result | 4 | 4 |
| `i64`, `u64`, `isize`, `usize`, `nint`, `size_t`, `ssize_t` | 8 | 8 |
| `f32` | 4 | 4 |
| `f64`, `float`, `double`, `number` | 8 | 8 |
| `string`, `str`, `cstr` | 8 | 8 |
| `T*`, `T~`, `T&`, `T[]`, `T[*]` | 8 | 8 |

`void` signifies the absence of a return value. The declaration `var x = 42;` gives `x` the type `int`. The type determines the representation of the variable throughout its lifetime. Assignment converts a new value to the type of the variable.

<a id="neru-bits"></a>
#### Numeric representations

The least significant byte of a multibyte number has the lowest address. For instance, `var x: int = 258;` stores `0x00000102`. If `&x` is 1000, the four bytes look like this.

```text
Address      1000  1001  1002  1003
Byte (hex)     02    01    00    00
```

Signed integers use two's complement. Eight one bits represent −1 for `i8` and 255 for `u8`. The range depends on the interpretation of the bits. See [Integer operations](#neru-integer-semantics) for signed operations on `u8` through `u64`.

| Bits | Signed value | Unsigned value |
| ---: | --- | --- |
| 8 | −128 … 127 | 0 … 255 |
| 16 | −32768 … 32767 | 0 … 65535 |
| 32 | −2147483648 … 2147483647 | 0 … 4294967295 |
| 64 | −9223372036854775808 … 9223372036854775807 | 0 … 18446744073709551615 |

A `bool` has one value bit. `false` represents 0 and `true` represents 1. Each array element occupies its own byte, so `bool[9]` occupies 9 bytes.

An `f32` has a sign bit, 8 exponent bits and 23 fraction bits. An `f64` has 1, 11 and 52 respectively. For example, `1.0` stored as `f32` has the bytes `00 00 80 3F`. The number 0.1 has no exact finite binary fraction. Rounding to nearest breaks ties in favor of an even low bit. Both formats include positive and negative zero, both signs of infinity and special NaN values.

<a id="neru-string-storage"></a>
#### Strings, buffers and length

A string variable holds the address of the first byte. Given `var a: string = "Neru";` and `var b: string = a;`, both variables hold the same address. The five bytes of the literal remain readable until process exit. Reassigning `b` changes only the address in `b`.

```text
a ──┐
    ├──> 4E  65  72  75  00
b ──┘     N   e   r   u  NUL
```

Pointer equality with `==` compares addresses. To compare string contents, use `str::eq(a, b)` from `bsc/str`. In UTF-8, `len("N")` gives 1, `len("Я")` gives 2 and `len("Язык")` gives 8. The first zero byte ends the string and is excluded from its length.

```n
var buf: char[5] = ['A', 'B'];
var p: char* = &buf[0];
```

The bytes are `41 42 00 00 00`. Here `len(buf)` gives the array capacity of 5, while `len(p)` scans the string and returns 2. When writing a string, reserve space for the terminating zero. A missing terminator can cause a read past the end of the buffer.

Evaluating `first + second` on two strings at run time allocates a separate buffer of `len(first) + len(second) + 1` bytes. The bytes of the first string are followed by those of the second and one terminating zero. For `"Ne"` and `"ru"` this takes five bytes. Releasing the result leaves the two input strings available.

```n
var first: string = "Ne";
var second: string = "ru";
var name: char* = first + second;
kill(name);
```

<a id="variables"></a>
### Variables and constants

These declarations can appear inside a function.

```n
var count: int = 3;
const var limit: int = 8;
var remaining = limit - count;
var { x: int = 1, y: int = 2 };
```

`var` declares a variable. Use `const var` for a constant. The compiler rejects direct assignment, increment and decrement of constants. A constant pointer can still designate mutable data. Add `: T` to write a type or omit it when the initializer determines the type. `auto` explicitly requests inference. `later` is a deferred type with experimental cases. Declarations inside a block are local to it and can shadow outer names.

An explicitly typed local without an initializer receives a zero value. For example, `var n: int;` starts at 0, and an uninitialized local record starts with zeroed fields. `later` has no general inference rule covering all execution paths in this release.

<a id="expressions"></a>
### Expressions and conversions

From highest to lowest precedence, expressions bind as follows.

| Level | Forms |
| --- | --- |
| Postfix | Function call, index, member access, postfix `++ --`, casts `-> ?->` |
| Prefix | `+ - ! ~ & * ++ --` |
| Arithmetic | `* / %`, then `+ -` |
| Shifts | `<< >>` |
| Comparisons | `< <= > >=`, then `== !=` |
| Bitwise | `&`, then `^`, then `\|` |
| Logical | `&&`, then `\|\|` |
| Conditional | `cond ? yes : no` |
| Assignment | `=` and compound assignments such as `+=` |

Binary operators at the same precedence level group left to right. Assignments and conditional expressions associate to the right. Parentheses specify grouping explicitly. Give large integer literals and mixed arithmetic explicit widths and signedness. The [preloaded library](#stdlib-nlib) supplies the fallback for the experimental `?->` conversion.

<a id="neru-evaluation-order"></a>
### Expression evaluation order

An expression can yield a value and change program state. Writing a variable, changing an array element and printing text are examples of side effects. A function call performs the side effects of its body.

Precedence determines how an expression groups its parts. Evaluation order determines when the program obtains their values and performs their side effects.

Within one thread, ordinary statements in a block execute in source order. Each statement completes before the next begins. `return`, `break` and `continue` change the subsequent flow of control.

| Expression | Evaluation order |
| --- | --- |
| `a + b`, `a * b`, `a < b`, `a & b` and other ordinary binary operations | Evaluate `a`, then `b`, then apply the operation to their values |
| `-a`, `!a`, `~a`, `a -> T` | Evaluate `a` once, then apply the operation |
| `f(a, b, c)` | Evaluate explicit arguments from left to right, then omitted defaults in parameter order, then enter the function |
| `obj.method(a, b)` | Determine the address of the object, then evaluate `a` and `b`. The method accesses the object through `this` |
| `a[i]` | Evaluate `i`, determine the element address, then read its value |
| `&a[i]` | Evaluate `i` and determine the element address. This requires no read of the stored value |
| `a && b` | Evaluate `a`. If it is false, return `false` immediately. Otherwise evaluate `b` |
| `a \|\| b` | Evaluate `a`. If it is true, return `true` immediately. Otherwise evaluate `b` |
| `a ? b : c` | Evaluate `a`, then only `b` if the condition is true or only `c` if it is false |
| `a.this` | Evaluate `a` once and preserve its value and type |

The function `mark` prints its argument and returns it. The output shows the order in which the program evaluates parts of each expression.

```n
@add("bsc/io");

dot mark(n: int) -> int {
    io::out(n);
    return n;
};

dot pair(a: int, b: int, c: int = mark(6)) -> int {
    return a * 100 + b * 10 + c;
};

dot main() -> sout {
    var n = mark(1) + mark(2) * mark(3);
    var p = pair(mark(4), mark(5));
    var ok = false && mark(7);
    var which = ok ? mark(8) : mark(9);
    io::out_line();
    return 0;
};
```

Program output

```text
1234569
```

The program calls `mark(1)` first. It then evaluates the right operand of addition by calling `mark(2)` and `mark(3)` and multiplying their results. The value of `n` is 7. The next statement evaluates two explicit arguments and the default for the third parameter. The value of `p` is 456. The false left operand of `&&` skips `mark(7)`. The conditional expression selects `mark(9)`.

Short-circuit evaluation lets a program check an index before reading the data.

```n
if (i >= 0 && i < len(values) && values[i] != 0) {
    io::out(values[i]);
};
```

The program accesses the element only for a valid index. Bitwise `&` and `|` evaluate both operands.

The built-in `sizeof(T)` obtains the size from the type. For a named fixed-size array, `len` and `length` obtain the element count from its declaration. Computing a string length requires reading bytes up to the first zero.

<a id="neru-assignment-order"></a>
### Assignment and mutation

In a simple assignment to a name, `x = value`, evaluate the right operand first, convert the result to the variable type and store it. The assignment expression yields the stored value.

The chain `a = b = 5` groups as `a = (b = 5)`. The program assigns `b` first, then `a`.

For `a[i] = value`, evaluate the index and determine the element address first. Then evaluate the right operand and store the result. In 0.0.5.0, field assignment `items[i].field = value` follows a different order. The right operand is evaluated before the field address, including `i`. This field order also applies to compound assignments. The current field value is read after computing its address.

For `x += value` and `a[i] += value`, the program performs these steps.

1. For an array element, evaluate the index and retain its address.
2. Evaluate the right operand.
3. Read the current variable or element value at the selected address.
4. Perform the operation and store the result.
5. Yield the new value.

If the right operand changes the same variable, the operation uses its updated value.

```n
var a: int[2] = [10, 20];
var i = 0;
a[i++] += (a[0] = 4);
var old = i++;
```

The index yields 0, then `i` increases to 1. The right operand stores 4 in `a[0]` and yields 4. The compound assignment reads 4, adds 4 and stores 8. The last statement stores 1 in `old` and increases `i` to 2. The array now contains `[8, 20]`.

Integer variables, fields and array elements support `+=`, `-=`, `*=`, `/=`, `%=`, `&=`, `|=`, `^=`, `<<=` and `>>=`. In a compound assignment the right operand converts to the storage type before the operation. Floating-point values support arithmetic compound assignments. For pointers, `+=` and `-=` apply byte offsets.

On numeric variables, fields and elements, `++` and `--` determine the address once and store the updated value before the next operand. Prefix updates yield the new value. Postfix updates yield the previous value. In `a[i++]++` the index changes once.

Simple numeric assignments yield the stored value after conversion. Given `a: u8[1]` and `y: int`, `y = a[0] = 300;` stores 44 in both.

<a id="neru-integer-semantics"></a>
### Integer operations

An integer of width `w` holds `w` binary digits. An unsigned interpretation represents values from 0 to `2^w − 1`. A signed interpretation uses two's complement and represents values from `−2^(w−1)` to `2^(w−1) − 1`.

Here `2^w` denotes mathematical exponentiation. In an N expression, `^` performs exclusive OR.

For a built-in binary operation on integers of different widths, the narrower value widens to match the other operand. In 0.0.5.0 this fills the additional high bits with zeros, including for negative values.

| Operation | Result |
| --- | --- |
| `+`, `-`, `*` | Keep the low `w` bits of the result and discard excess high bits |
| `/` | Signed division with the quotient truncated toward zero |
| `%` | Remainder `a - (a / b) * b`. A nonzero remainder has the sign of the dividend |
| `==`, `!=` | Compare bit patterns for equality or inequality after matching widths |
| `<`, `<=`, `>`, `>=` | Compare operands using signed interpretation |
| `~` | Invert each bit |
| `&`, `\|`, `^` | Bitwise AND, OR and exclusive OR |
| `<<` | Shift left and fill vacated low bits with zeros |
| `>>` | Shift right and copy the high bit into vacated positions |

In 0.0.5.0 ordinary `/`, `%`, `>>` and ordering comparisons use signed interpretation even for `u8`, `u16`, `u32` and `u64`. For example, dividing two `u8` values with bit patterns 255 and 2 yields 0. Eight one bits represent −1 under signed interpretation. Widening both operands to `int` before division yields 127.

```n
var x: u8 = 255;
var y: u8 = 2;
var a = x / y;
var b = (x -> int) / (y -> int);
```

The entire nonnegative range of `u32` fits into `i64`. This version has no built-in integer wider than `u64`.

Integer division and remainder require a nonzero divisor. Dividing the minimum signed value by −1 exceeds the signed range at that width. A shift count must be between 0 and `w − 1`. Outside these conditions, the program has no guaranteed numerical result. The minimum and −1 restriction applies to both `/` and `%`. For ordinary shifts use the width after widening both operands. For compound shifts use the destination width.

In 0.0.5.0 an expression consisting entirely of integer literals can use 64-bit intermediate values before producing an `int` result. This is observable on overflow. For example, `(2147483647 + 1) < 0` yields `false`, while `var x: int = 2147483647;` followed by `(x + 1) < 0` yields `true`. Where overflow matters, store intermediate values in variables of the required width.

<a id="neru-conversion-semantics"></a>
### Value conversions and conditions

The conversion `value -> T` evaluates its operand once. It binds more tightly than prefix minus. In `-x -> T`, the conversion of `x` occurs before negation. `(-x) -> T` reverses this order.

| Conversion | Behavior in 0.0.5.0 |
| --- | --- |
| Integer to a narrower integer | Keep the low bits |
| Integer to an integer of the same width | Preserve the bit pattern |
| Integer to a wider integer | Fill the new high bits with zeros |
| Integer to `bool` through `->` | Keep the low bit. `2 -> bool` yields `false`, `3 -> bool` yields `true` |
| `bool` to integer | `false` yields 0, `true` yields 1 |
| Integer to `f64` | Interpret the source bits as a signed integer, then round to a representable floating-point value |
| `f64` to integer | Discard the fractional part toward zero. The result must fit the signed range of the destination |
| Pointer to integer | Obtain the numerical address representation at the destination width |
| Pointer to pointer | Preserve the address. The programmer is responsible for size, alignment and accessibility through the new type |
| Integer to `char*` | Allocate a 32-byte buffer and write the decimal representation of the value converted to `int`, followed by a zero byte. Release the buffer with `kill` |

For example, `var n: i8 = (-1) -> i8;` stores eight one bits. After `n -> int`, the low eight bits remain set and the other bits are zero. The result is 255.

For the explicit conversion `true -> f64` this version interprets the single set bit as the signed value −1. Use `(true -> int) -> f64` to obtain 1.0.

An explicit conversion from an integer to a type ending in `*` uses the same formatting operation as conversion to `char*` in this version. Use `&` to obtain a pointer to an existing variable.

For `value ?-> T`, a range check applies when narrowing an integer. A destination of width `w` accepts values from `−2^(w−1)` to `2^(w−1) − 1`, inclusive. Source bits are interpreted as a signed number. The check is the same for signed and unsigned destination names.

A successful check keeps the low bits. An out-of-range value invokes `CAST_FALLBACK`. The handler receives the source value converted to its parameter type. Its return value converts to the destination type. The default `err(int)` prints the number to standard error and returns 0.

```n
var a: u8 = 200 -> u8;
var b: u8 = 200 ?-> u8;
var c: u8 = (-1) ?-> u8;
```

`a` receives 200. The check for `b` uses the range −128 to 127, so the default handler prints 200 and `b` receives 0. The value −1 passes the check and `c` receives the bit pattern 255.

Widening an integer, changing signedness at the same width and converting a floating-point number to an integer skip this range check.

A conversion to `f32` rounds at the cast. Arithmetic on two `f32` values uses single precision. With an `f64` operand, the other numeric operand converts to `f64`. Implicit conversion of `true` to floating point yields 1.0. Floating-point remainder uses a quotient truncated toward zero. Conversion to an integer requires a finite value within the signed range after truncation, including for `?->` and unsigned destinations.

Conditions in `if`, `while`, `for`, `match`, logical operations and `?:` test the entire value.

- A `bool` supplies its own truth value.
- For integers, zero is false.
- For pointers, `null` is false. An empty string at a valid address is true.
- For floating-point numbers, both zeros and NaN are false. All six comparisons with NaN, including `!=`, yield `false`.

As a result, `if (2)` selects the true branch and `if (2 -> bool)` selects the false branch.

In `cond ? yes : no`, `yes` determines the result type. If selected, `no` converts to the same representation. Either branch may contain an assignment. For example, `cond ? x = 1 : y = 2` changes one variable.

<a id="neru-argumentation"></a>
### Argumentation

Parentheses are called argumentation. In a call they enclose arguments, and in an expression they control grouping. The standalone `(this)` form produces a `string` with the text `(this)`. The expression `x.this` reads the current value of `x`.

```n
@add("bsc/io");

dot main() -> sout {
    var x = (this);
    io::out(x.this);
    return 0;
};
```

This prints `(this)`.

The `(this)` form produces the same string inside a method. The bare name `this` in a method denotes the receiver. The `.this` suffix evaluates its left operand and returns the same value and type. For example, `(2 + 3).this` yields 5. Use this suffix for reads.

<a id="neru-functions"></a>
## Functions

Declare a function with `dot name(parameters) -> Result { ... };`. Each parameter uses `name: Type`. A function returns a value with `return expression;`. Use `void` for a function without a value. `dot main() -> sout {};` is a program entry point whose default exit status is zero. A `sout` result uses a 32-bit integer. The final semicolon after an ordinary function body is optional.

```n
dot add(x: int, y: int = 2) -> int {
    return x + y;
};
```

Variants of a function can follow one another after the first body or appear as separate overload declarations. Calls can omit arguments with defaults. Named argument syntax parses, but this compiler passes the values in written order. A named return has the form `dot answer() -> result: int { result = 42; };`. `save` parameter state, multi-result `uobj` forms, and custom `oper` declarations have experimental cases.

Parameters are visible in the function body. A named result is a local initialized to zero. A bare `return;` and falling off the end return its current value. An ordinary value-returning function without a named result falls through to a zero value. The result slot does not call `init`. A local that hides its name leaves the slot used by `return;` unchanged. An explicit `return expr;` supplies the value of `expr`.

<a id="neru-call-names"></a>
### Name lookup at a call

The compiler binds `f(x)` to a set of variants of `f` and then selects one variant. This selection holds for every runtime value of `x`.

1. Resolve module imports, aliases and namespaces. Lookup starts in the current namespace and proceeds through each enclosing namespace to file scope. `@export` exposes all variants of the exported name. An inaccessible member of an imported module causes error `6:03:07`.
2. An explicit call `f<T>(x)` substitutes the type arguments before selecting a variant of the resulting specialization. An ordinary `f(x)` looks up an ordinary function. When both `dot f(...)` and `template<T> dot f(...)` exist, the presence of `<T>` determines which declaration is used. Two separate templates with the same qualified name cause error `6:04:02`.
3. `C(args)` constructs an object when `C` names a type and there is no ordinary function of that name. Declaring a type and a function of that name in the same scope causes `3:01:01`. `sizeof(T)` and calls to `len(a)` or `length(a)` on a fixed-size array, including a row of a matrix, have built-in handling.
4. For an ordinary call, look up the resolved full function name. If `ns::f` remains unresolved, version 0.0.5.0 also tries the short name `f`. This allows calls to external functions declared inside a namespace.
5. If a short name `f` remains unresolved inside a method, lookup continues with methods of the current type. The final fallback accepts a unique visible qualified name ending in `::f`. Two such qualified names make the short form ambiguous. Use `a::f` or `b::f` to select one.

An ambiguous short name and tied scores for variants of the same function have different outcomes. If ordinary function lookup fails, compiler version 0.0.5.0 emits warning `5:03:12`. At run time the expression evaluates the supplied arguments and yields the integer 0. An unknown method on a receiver of a known type produces an error with the same code. Using an overloaded function as a value, for example to pass a function address, selects its first variant. External variants are registered before ordinary definitions.

<a id="neru-overloads"></a>
### Overload resolution

Variants within a declaration follow their written order. For separate declarations of the same name, `@extern` declarations come first, followed by ordinary declarations in source order. A call may precede the declaration of the function body.

Let `p` be the total number of parameters of a variant and `m` its minimum argument count. Compute `m` by subtracting the number of consecutive trailing parameters with defaults from `p`. For `f(a: int, b: int = 2, c: int = 3)`, `p = 3` and `m = 1`. External declarations use `m = p`.

Let `n` be the number of supplied arguments. The compiler performs these steps.

1. Determine the types of the explicit arguments. Match them to parameters by position. For example, given `code(x: int, y: int)`, the call `code(y = 2, x = 3)` passes 2 to `x` and 3 to `y`. The experimental `$command.b = v` decorator replaces an expression at an existing argument position identified by `b` in the first variant.
2. Select all variants with `p = n`. A nonempty group excludes all variants requiring omitted defaults.
3. If the first group is empty, select all variants with `m <= n <= p`. An empty group produces error `5:03:13`.
4. For each variant in the selected group, sum the scores for supplied arguments. Omitted parameters contribute zero. The expected result type, parameter names and contract conditions contribute nothing to this score.
5. Choose the highest total. A tie selects the first variant in declaration order. There is no minimum score.
6. Substitute omitted defaults for the selected variant and check whether each argument can be converted to the corresponding parameter type. A failed conversion stops selection with error `5:03:14` without retrying other variants.

For each argument and parameter pair, apply the first matching row.

| Points | Condition |
| ---: | --- |
| +4 | Matching value representations as defined below |
| +2 | Two integers of different widths, two distinct record types or two different fixed-size array types |
| −2 | Exactly one side is an address |
| 0 | All other pairs, including `f32` with `f64` and an integer with a floating-point value |

Integer comparison uses bit width. `int`, `i32` and `u32` all match exactly, as do `char`, `i8` and `u8`. A `bool` has one value bit. Floating-point types match at equal precision. Records must have the same declared type. Arrays must match in length and element representation.

Pointers, `T&`, `T[]`, `string` and `null` share one address representation. The pointee type contributes nothing to the score. For example, `&x` gives both `f(p: int&)` and `f(p: int*)` 4 points. Pass `&x` for `T&`. Passing `x` itself does not take its address. Given `a: int[2]`, `f(a)` passes the array value. Pass `&a[0]` for an `int[]` parameter.

At run time the program evaluates explicit arguments once each from left to right, then evaluates omitted defaults at the call site in parameter order. After converting arguments to the parameter types, it enters the selected function. Its contract determines whether the ordinary or fallback body executes. For an ordinary call, `$command.b` replaces the expression at the position of `b` in the first variant. Only the replacement is evaluated and scored.

```n
dot pick(x: i64) -> int { return 1; }
        (x: int, y: int = 0) -> int { return 2; };
dot tag(x: i16, y: int) -> int { return 3; }
       (x: int, y: i16) -> int { return 4; };

dot main() -> sout {
    return pick(5) * 100 + tag(1, 2) * 10 + tag(1, 2 -> i16);
};
```

The exit status is 134.

- `pick(5)` selects the first variant. It alone has exactly one parameter. The `int` value 5 scores 2 points for conversion to `i64`.
- `tag(1, 2)` scores `2 + 4 = 6` and `4 + 2 = 6`. The variant returning 3 appears first.
- `tag(1, 2 -> i16)` scores `2 + 2 = 4` and `4 + 4 = 8`. The second variant returns 4.

When passing an integer to a wider integer parameter, version 0.0.5.0 fills the high bits with zeros. For example, passing `-1` of type `int` to `i64` gives 4294967295. Narrowing retains the low bits. Integer and floating-point conversions use signed integers and discard the fractional part when converting to an integer. Use finite floating-point values within the result range. When passed to a floating-point parameter, the `bool` values `false` and `true` convert to 0 and 1.

A free name in a default expression may refer to a caller's local variable. Given `dot f(x: int, y: int = x) -> int { return y; };` and a local `var x: int = 10;`, the call `f(5)` returns 10. Compute values that depend on other parameters inside the function body. An imported template can already have a name bound to the declaration in its own module. A local of the caller cannot hide such a resolved name.

Separate declarations and variants within them are visited in source order. Each ordinary variant has its own body, even with the same parameter count. Checks `5:03:13` and `5:03:14` occur during a build, so `--check` can miss a call error.

<a id="neru-method-selection"></a>
### Methods, initialization and operators

For `obj.method(args)`, lookup uses methods of the declared type of `obj`. The address of `obj` is passed as the hidden `this` parameter before explicit arguments. This adds one to both the parameter count and the argument count. The address match gives all variants the same 4 points. Remaining positions follow ordinary call scoring. Writing `this` explicitly in the parameter list supplies the same receiver slot. The address is computed before the arguments. The limit of 256 counts written parameter positions, including an explicit `this`.

Inside a method, `this.method(args)` names the receiver explicitly. A short call `method(args)` first looks for an ordinary function. If it resolves to a method of the current type, the compiler supplies the receiver before matching explicit arguments and defaults. A type-qualified call `C.method(args)` passes a null receiver address. Such a method must avoid reading or modifying instance fields.

For `C(args)`, lookup selects the first `init` variant with the exact parameter count. If none matches, it selects the first variant accepting the argument count with defaults. This selection uses no type scores. At run time the call first creates a zero-initialized value of `C`. When the type has no `init`, the supplied expressions are evaluated and the object retains its initial value. A local declaration `var c: C;` automatically calls the first `init` with no explicit parameters, if present.

The experimental binary `oper (this)+(int n)` uses the record type on the left of `+`. For a variable, field or array element it receives the address of that object. A call returning a record by value supplies a temporary. Reading `obj[i]` on a local record looks up `oper [(index: int)]`. Both forms use the first variant of the corresponding operator. The binary operator converts its right operand to the parameter type. Supply the required index type directly for the index operator.

```n
class Box {
    public {
        var n: int;
        oper init(x: i64) { this.n = 1; }
                 (x: int) { this.n = 2; };
        dot test(x: i64) -> int { return 1; }
                (x: int) -> int { return 2; };
    };
    oper (this)+(int n) -> int { return 3; };
    oper (this)+(i64 n) -> int { return 4; };
};
dot main() -> sout {
    var box: Box = Box(5);
    var sum: int = box + (5 -> i64);
    return box.n * 100 + box.test(5) * 10 + sum;
};
```

The exit status is 123. The first `init` sets `n = 1`. The variants for `box.test(5)` score 6 and 8 points including `this`, so the call returns 2. The first `+` body returns 3.

<a id="neru-control-flow"></a>
## Control flow

<a id="branches"></a>
### Branches and loops

N has `if`/`else`, `while`, C-style `for (var i: int = 0; i < 5; i++)`, and range `for`. `break` exits an enclosing loop and `continue` advances it. Block-local declarations shadow outer names. In a C-style header any of the three parts may be omitted. Both semicolons remain. An absent condition is true, as in `for (;;) { break; };`.

```n
for (>0...<=6(2) as i) {
    io::out(i);
};
```

The general form is `for (START...END(STEP) as name) { ... };`. Omit `(STEP)` for a stride of 1. Start, end, and step are evaluated once in that order. The example visits 2, 4, and 6.

A bare range ascends, includes the start, and excludes the end. `<END` and `<=END` specify an ascending end test, `>END` and `>=END` a descending test. A start prefix `>`/`>=` selects ascending and `<`/`<=` descending. When both prefixes are written, they must describe the same iteration direction or compilation fails. A strict start advances by one full stride before entering the loop. A bare end with a descending start is exclusive in the descending direction. A range that starts beyond its end in the chosen direction is empty. Equal bounds produce one visit if both include that value, and zero visits otherwise.

A floating-point operand selects double precision. Each value is computed as the start plus or minus the index multiplied by the step. The loop stops if the next value wraps around or rounding prevents it from advancing.

Step is a positive finite magnitude. A visibly invalid literal is diagnosed and a computed nonpositive or nonfinite step yields an empty loop. A comparison prefix in the step, such as `(<0.01)`, is a syntax error.

With only one trailing argument list, `value(2)` means an end value and step. A zero-argument call such as `end()` can be the end bound directly. Group a call with arguments as `(end(5))` when the step is omitted. Write `end(5)(2)` to specify both a call and a step.

An integer range counter is at least 32 bits wide. A `u32` operand widens it to 64 bits, while `u64` or `usize` selects unsigned comparison. In a floating-point range, comparison with NaN produces no iteration. The step must be finite and positive. In both range and C-style `for` loops, `continue` goes to the update before the next test. Range bounds are evaluated in the outer scope. Signed integer bounds widen with the sign bit. With an unsigned 64-bit end of 2, the ascending range starting at −1 is empty.

<a id="match"></a>
### Guarded match

```n
match symbol as s {
    (s == 's') io::outln("Hello!");
    (s == 'x' || s == 'l') {
        io::outln("Goodbye!");
        return 0;
    };
    (_) io::outln("Unknown symbol");
};
```

This example belongs inside a function with `symbol` declared and `bsc/io` imported. `match` evaluates its subject once, binds the alias for the guards and arms only, then runs the body of the first true guard. Write at least one arm. Each guard uses parentheses and a scalar value. Zero and null are false. Each body is a statement or a block. `(_)` is the optional final fallback. With no match, execution proceeds after the statement. Use `||` when an OR must short circuit. `|` evaluates both operands.

<a id="neru-control-order"></a>
### Block execution order

`if` evaluates its condition once. If true, it executes the first block. Otherwise it executes `else` when present. In an `else if` chain, each subsequent condition is evaluated only after all preceding conditions have yielded false.

`match` evaluates its subject once and stores the result in the local variable named after `as`. It tests guards from top to bottom. Side effects of a false guard remain in effect when the next guard is tested. After the selected arm finishes, execution proceeds past the `match` unless the arm transfers control elsewhere.

| Loop | First entry | After the body or `continue` |
| --- | --- | --- |
| `while (condition)` | Test the condition | Test the condition again |
| `for (init; condition; step)` | Execute `init` once, then test the condition | Execute `step`, then test the condition |
| `for (start...end(step) as i)` | Evaluate `start`, `end`, `step`, then test the initial value | Update the counter and check progress and the final bound |

A false initial condition skips the body. `break` leaves the nearest loop immediately and skips its step and next test. `return` evaluates its expression first, then exits the current function or lambda.

In an integer range, changing the counter inside the body changes the value to which the next step is added or from which it is subtracted. In a floating-point range, the next value is calculated from the original start and the iteration number. Changing the counter inside the body can affect the progress check.

<a id="lambda"></a>
### Lambda expressions

```n
io::out(() { return 3 * 5; });
```

`() { ... }` runs inline as an expression inside a function. It can read and update visible outer variables. A lambda-local `return` ends the expression and supplies its value. All paths in a value-producing lambda must return compatible values. A lambda with no result can stand alone as a statement. Nested lambdas have their own return paths. `break` and `continue` inside a lambda require a loop inside that lambda. This syntax has zero parameters and yields the result directly. A `match` with a final `(_)` and a return on every arm covers all paths.

<a id="neru-data-types"></a>
## Arrays, pointers and user-defined types

<a id="arrays"></a>
### Arrays and pointers

`T[n]` contains `n` consecutive values of type `T`. The length belongs to the type. There is no length field preceding the first element. For a variable `a` of type `T[n]`, both `len(a)` and `length(a)` yield `n`. Indices start at zero.

```n
var readings: int[4] = [12, 14, 16, 18];
```

If the first byte is at address 1000, the array occupies these 16 bytes.

```text
             [0]          [1]          [2]          [3]
             1000         1004         1008         1012
             0C 00 00 00  0E 00 00 00  10 00 00 00  12 00 00 00
```

Let `s` be the size of one `T` in bytes. The array size is `n * s` and its alignment is the alignment of `T`. Element `i` starts at byte offset `i * s` from the beginning. For a record, `s` includes all padding.

In 0.0.5.0 use an integer literal or a name initialized with an integer literal for the length. Changing such a variable later leaves the array length fixed. If the compiler cannot determine the length, the declaration can produce only a pointer. For a size known at run time, [allocate storage](#neru-heap) and track the element count separately. The name refers to the nearest visible declaration. After `var n = 2; n = 3;` a new `int[n]` in the same scope still has length 2.

Check `i >= 0 && i < len(readings)` before accessing an element. The compiler detects some invalid indices known at compile time. There is no general run-time bounds check. Index 4 here lies past the last element.

<a id="neru-array-init"></a>
#### Array initialization and copying

```n
var a: int[4] = [10, 20];
var b: int[4];
b = a;
b[0] = 42;
```

Missing elements of a local array start at zero. Omitting the list zeroes every element. The assignment `b = a` copies all four values. After the write to `b[0]`, the arrays contain `a = [10, 20, 0, 0]` and `b = [42, 20, 0, 0]`. For elements of pointer type, copying the addresses gives both arrays access to the same data.

These rules also apply when initializing a fixed-size array.

- Extra expressions beyond the local array length are skipped without evaluation.
- `var b: int[4] = a;` and `var b: int[4] = identity<int[4]>(a);` both copy the entire array. The initializer must have a matching array representation.
- A global `int` array accepts a constant list. Missing elements start at zero, so `var a: int[3] = [1, 2];` gives `[1, 2, 0]`.

<a id="neru-array-shape"></a>
#### Nested arrays

In `int[3][2]` the first suffix forms a row of three `int` values. The second forms an array of two rows. Each row occupies 12 bytes and the matrix occupies 24. Byte offsets from the start of the matrix follow row order.

```text
           col 0   col 1   col 2
row 0          0       4       8
row 1         12      16      20
```

With `var m: int[3][2];`, `len(m)` is 2 and `length(m[0])` is 3. The outer index selects a row. For `m[1][2]` the offset is `(1 * 3 + 2) * 4 = 20`. The pointer `var rows: int[3]* = &m[0];` advances 12 bytes per row, so `rows[1][2]` selects the same cell. Check the row and column bounds separately.

```n
var matrix: int[6];
var row = 1;
var column = 2;
matrix[row * 3 + column] = 42;
```

<a id="neru-array-arguments"></a>
#### Array and pointer parameters

```n
dot change(values: int[4]) -> int {
    values[1] = 32;
    return values[1] + len(values);
};

dot replace(values: int*, size: int) {
    if (size > 1) { values[1] = 32; };
};
```

Given `var a: int[4] = [5, 6, 7, 8];`, the call `change(a)` passes the array by value. It returns 36 and the caller still sees 6 in `a[1]`. The call `replace(&a[0], len(a))` passes a copy of the address and the length. The store through this address sets `a[1]` to 32.

Parameters of type `T[]` and `T[*]` likewise hold just an address. Pass `&a[0]` for a nonempty array. Passing the whole array `a` to an `int[]` parameter can produce error `5:03:14`. The caller is responsible for the size and lifetime of the accessible region.

<a id="neru-pointers"></a>
#### Pointers, references and offsets

`&value` obtains the address of a variable, field or element. `T*` and `T~` denote pointers. `null` denotes the absence of a target. Reads and writes require a valid address of a live object with the appropriate size and alignment. In 0.0.5.0 the expression `*p` can yield the address itself. Use `p[0]` to read or write the first element.

```n
var values: int[3] = [258, 511, 9];
var p: int* = &values[0];
var q = &values[0];
```

Index 1 on `p` gives an offset of 4 bytes, so `p[1]` reads 511. Adding an integer to a pointer applies a byte offset. `p + 1` points to the second byte of 258, and `p + 4` equals `&values[1]`. Use `&p[1]` to reach the next element.

The inferred `q` keeps the element type of `&values[0]`, so `q[1]` also reads 511. A typed pointer field or function result uses its declared element type. Both `float*` and `f64*` have an 8-byte index stride. If the element type is unknown, an untyped address uses a byte stride.

```n
dot increment(value: int&) { value[0] += 1; };
```

A `T&` parameter stores an address. Supply it explicitly. After `var x: int = 3;` and `increment(&x);` the value of `x` is 4.

<a id="records"></a>
### Records, classes and objects

`form`, `class` and `object` declare types. Each variable of such a type has its own fields. For example, `var a: T; var b: T;` creates two instances even for `object T`. Inside a method `this` denotes the current instance. Use `obj.member` for member access and `ns::member` for a declaration in a `namespace`.

| Feature in 0.0.5.0 | `form` | `class` | `object` |
| --- | --- | --- | --- |
| `var` fields, `dot` methods and `this` | Yes | Yes | Yes |
| `public` or `private` before a member | Yes | Yes | Yes |
| `public { ... }` and `private { ... }` blocks | No | Yes | Yes |
| Access control enforced | No | No | No |
| `dot init` and `oper init` | Yes | Yes | Yes |
| `oper` for `+` and `[]` | Yes | Yes | Yes |
| Declaration without a body | No | Yes | Yes |
| Base name `@Base` in a declaration | No | Yes | Yes |
| Inheritance of fields and methods | No | No | No |
| Passing and returning by value in N | Yes | Yes | Yes |

A visibility block supplies its modifier to members without an explicit one. Outside such a block, an unmarked member has unspecified visibility. In this version even a `private` field or method is accessible from outside the type. In a `form` put the modifier on each applicable member. A `public { ... }` block inside a `form` produces error `2:02:02`.

The declaration `class Child @Base { var x: int; };` records the base name. `Child` has only the field `x`. Calling a method declared solely in `Base` produces error `5:03:12`. To include a `Base` instance in `Child`, declare a field `var base: Base;` and access its members through that field.

Passing an instance by value copies its fields, including pointer values. See [Object initialization and copies](#neru-init) and [External calls and ABI](#neru-extern). All three types follow the [initializer and operator selection rules](#neru-method-selection).

`#? (condition)` adds a function contract and `# { ... }` supplies its fallback body.

A contract that depends on parameters is evaluated before the ordinary body. A false condition selects the fallback body. Without a fallback, the compiler can reject a call it proves invalid. A runtime failure writes to stderr and returns a zero value or completes a `void` call.

<a id="neru-record-layout"></a>
#### Field layout

An instance of a `form`, `class` or `object` contains fields in declaration order and padding for alignment. Methods are stored separately and receive the instance address through `this`. A nested record or fixed array occupies space inside its parent. A pointer field takes 8 bytes regardless of the size of its target.

1. Start at offset 0. Round the current offset up to the next multiple of the field alignment, keeping an already aligned offset.
2. Place the field at that offset, then add its size. Repeat for each successive field.
3. The record alignment is the largest field alignment. Round the final offset up to a multiple of that alignment. The resulting size gives the stride in an array of records.

An empty record has alignment 1 and size 0. Elements of an array of that type share an address.

```n
form Reading {
    var flag: bool;
    var value: int;
    var kind: u8;
};
```

| Offset | Contents |
| --- | --- |
| 0 | `flag` |
| 1…3 | Padding before `value` |
| 4…7 | `value` |
| 8 | `kind` |
| 9…11 | Tail padding to align the next `Reading` in an array |

A `Reading` occupies 12 bytes with alignment 4. In a `Reading[3]` the `value` field of the second element starts at offset `12 + 4 = 16`. Compare records field by field. Padding bytes do not determine the record value. An empty `form Empty {};` has size 0.

<a id="neru-sizeof"></a>
#### Measuring a type

`sizeof` reports the size in bytes for the target layout. `sizeof(f32)` gives 4, `sizeof(f64)` and `sizeof(float)` give 8, and `sizeof(Reading)` gives 12. A direct query for an unknown type produces `5:02:03`.

Inside a template, `sizeof(T)` computes the size of the substituted type including field layout and alignment. This gives the actual size of 12 bytes for `bytes<Reading>()`.

```n
template<T> dot bytes() -> int { return sizeof(T); };
```

| Call | Size in bytes |
| --- | ---: |
| `bytes<bool[9]>()` | 9 |
| `bytes<int[3][2]>()` | 24 |
| `bytes<Reading>()` | 12 |
| `bytes<Reading[3]>()` | 36 |
| `bytes<int*>()` | 8 |
| `bytes<float>()` | 8 |

<a id="neru-templates"></a>
### Templates

Prefix a function, class, object or form declaration with `template<...>`. Each parameter names a type parameter. Supply its type explicitly at each use, including for function calls. The compiler creates a specialized declaration for each distinct set of type arguments during module loading.

```n
template<T> dot identity(value: T) -> T {
    return value;
};

template<T> form Pair {
    var first: T;
    var second: T;
};

dot main() -> sout {
    var answer: int = identity<int>(42);
    var pair: Pair<int>;
    pair.first = answer;
    pair.second = 7;
    return 0;
};
```

Template parameters currently represent types. Supply type arguments explicitly for function and type applications. There is no separate syntax for a replacement body for a specific type. A compilation can generate up to 256 distinct specializations. A first use of `Box<Box<int>>` counts twice, once for each distinct type.

Templates specialize after import resolution. Names in a template body resolve in its declaring module. In `Box<Box<int>>` the two `>` characters close two type argument lists. The compiler reuses a specialization for the same declaration and resolved argument spellings. Different spellings of a built-in type may create separate specializations.

UOOP is part of the language design. This release provides no general contract for runtime type changes or access control through `stable`, `unstable` and `later`. The examples here use supported forms with explicit types.

<a id="neru-lifetime"></a>
## Lifetime and ownership

Scope determines where a variable can be named. Lifetime determines when the object can be used, including through a pointer. The owner of a resource is responsible for releasing it.

<a id="neru-local-lifetime"></a>
### Locals and parameters

Each function invocation has its own parameters and local variables, including recursive calls. Each execution of a declaration inside a loop initializes the variable anew. Falling through a block, `break`, `continue` and `return` end the lifetimes of local variables in the blocks they leave. Their storage can be reused.

```n
var x = 10;
if (true) {
    var x = 20;
    io::out(x);
};
io::out(x);
```

The inner name hides the outer one. The program prints `2010`. The outer variable remains alive while the inner block runs.

`return` evaluates its result before the function exits. A local record can be returned by value. The following example returns the address of a local `x`. By the time the caller receives the address, the lifetime of `x` has ended. Reading or writing through that address is invalid.

```n
dot dangling() -> int* {
    var x: int = 42;
    return &x;
};
```

The same restriction applies to addresses of fields and elements of local arrays. To return several numbers, pass in a caller-owned buffer or return a record with an inline array.

<a id="neru-init"></a>
### Object initialization and copies

An explicitly typed local declaration without an initializer zeroes the data. Integer and floating-point fields start at zero, booleans at `false` and pointers at `null`. A single object then calls the first available `init` with no explicit parameters. To supply arguments, use `C(args)` and the [initializer selection rules](#neru-method-selection).

```n
class Counter {
    public var value: int;
    public dot init() { this.value = 42; };
};
```

After `var c: Counter;` the field `c.value` holds 42. Both elements of `var counters: Counter[2];` are zeroed. Array construction in 0.0.5.0 skips per-element calls to `init`. A field initializer such as `var value: int = 9;` can also be skipped. Set required values in `init` or assign the fields explicitly. An embedded record field is also zeroed without calling its own `init`.

In `var other: Counter = c;` the field values are copied. Updating `other.value` affects only the copy. A pointer inside a record is copied as an address. Both records observe changes to the data at that address. The target must remain alive through the last access.

<a id="neru-persistence"></a>
### Globals and save parameters

A global variable exists before entry to `main` and lives until process exit. Changes to a global counter persist across calls. All threads accessing that declaration share the same cell. Global records without an initializer start at zero. Their `init` methods do not run automatically.

```n
dot counter(step: int, total: save int = 0) -> int {
    total += step;
    return total;
};
```

Successive calls to `counter(2)`, `counter(3)` and `counter(4)` give 2, 5 and 9. The experimental `save` parameter uses a shared cell initialized to 0 here. Integer and boolean literals are supported as initial values. On entry the function copies the saved value into a local parameter. A normal return writes the current local value back. This includes both explicit return and fallthrough in a contract fallback body. Different overloads have separate cells.

An explicit argument in the `save` position is evaluated, but the local parameter still receives the persisted value. A recursive call sees the latest write to the shared cell. The outer call can overwrite that result on return. Protect concurrent calls from different threads with [one mutex](#neru-thread-locks) around the entire call.

<a id="neru-heap"></a>
### Dynamic storage and release

`mem::alloc(size)` requests a positive number of bytes and returns the starting address or `null` on failure. For `n` elements of `s` bytes, check `s > 0 && n > 0 && n <= 2147483647 / s` before multiplying. The byte count will then fit an `int`. The contents of a new block are unspecified until written. `mem::zalloc(size)` fills the block with zeros and assumes successful allocation in this version.

```n
@add("bsc/mem");

dot main() -> sout {
    var block: char* = mem::alloc(16);
    if (block == null) { return 1; };
    var values: int* = block -> int*;
    values[0] = 10;
    values[1] = 20;
    values[2] = 30;
    values[3] = 40;
    mem::release(block);
    return 0;
};
```

`block` and `values` point to the same 16 bytes. Converting the address selects the element access type. The allocation lives until released, even across a return from the allocating function. Release it exactly once at its original address. An interior element address is invalid for release. After `release` all copies of the address and pointers into the block become invalid.

An allocation survives the end of the pointer variable’s scope. The owner must call `mem::release`, `mem::freed` or a compatible deallocator once on each exit path, or transfer that responsibility to the recipient. For example, `'a' * 5` creates a buffer holding `"aaaaa"` that can be released with `kill`. Passing a literal, local array or global variable to `kill` is invalid.

The [memory containers](#stdlib-mem) also require an explicit `release()`. `mem::allocated<T>` stores the supplied value immediately. A `mem::UNallocated<T>` acquires a block on a successful `allocate(value)`. The program remains responsible for initializing every field of `T` and releasing its nested resources.

<a id="neru-modules"></a>
## Modules

`@add` searches the importing file's directory, the current working directory, `-I` directories in argument order and the standard library. At each location it tries the literal path and then the path with `.n` appended when the path has no extension. Imports are resolved during compilation, and importing the same canonical file through two bindings shares its state. Cycles are diagnosed.

```n
// operations.n
dot internal() -> int { return 42; };
dot answer() -> int { return internal(); };
@export("ops") { answer(); };
```

| Import | What the caller uses |
| --- | --- |
| `@add("operations");` | `ops::answer()`, using the namespace named in the export |
| `const local var { calc = @add("operations") };` | `calc::answer()`, using the caller's alias |
| Bare import of a file with `@export { answer(); };` | Listed names enter the enclosing namespace |
| Import with no `@export` | All declarations exposed by the module enter the raw import scope or the caller's alias |

Save the caller as `main.n` in the same directory as `operations.n`. If both files are in the repository root, run `build/nlang --run main.n -o module-demo` there. Otherwise pass the path to `main.n`. The program prints 42.

```n
// main.n
@add("bsc/io");
const local var { calc = @add("operations") };

dot main() -> sout {
    io::out(calc::answer());
    return 0;
};
```

Place at most one `@export` block at file scope. Each entry is a declaration or namespace name, such as `answer;`, `answer();`, or `nested::value;`. An entry exposes all overloads of the selected name. The example exposes `answer` and keeps `internal` available to its implementation. Alias bindings act as namespaces during compilation.

The [standard library reference](#stdlib) gives import paths, public names and usage contracts.

| Directive | Purpose |
| --- | --- |
| `@add`, `@export` | Load modules and declare their public names |
| `@del` | Remove an imported module or binding from the current import context |
| `@def` | Define a compiler-provided name |
| `@use`, `@preset` | Compiler context and preset forms, with experimental cases |
| `@extern("library") { ... };` | Declare [external functions](#neru-extern) and optionally add a link library. Omit the argument when the linker already has the symbol. |
| `$target("windows")`, `$target("linux")` | Include the following declaration for the selected target OS |

The loader identifies files by `weakly_canonical` paths, including resolvable symlinks. Two aliases of one file refer to the same declarations. `@del(alias);` removes that alias binding, and `@del("path/to/module");` removes imports of the resolved file in the current module. Without `@export`, visible imported names are exported too. A visible name that would bind to different declarations produces a loader error.

<a id="neru-extern"></a>
## External calls and ABI

`@extern` declares a function by its external name. Caller and library must agree on the symbol, types, argument order and return convention. Match `int`, `i64`, `f32`, `f64` and pointers to their C counterparts of the same width. For example, `dot read_value(p: int*) -> int;` corresponds to `int read_value(int *p);` with a 32-bit `int`. For a function implemented in C++, use `extern "C"` for C linkage.

<a id="neru-extern-records"></a>
### Passing and returning records

In 0.0.5.0 exchange records with C through pointers to data with an agreed [field layout](#neru-record-layout). Supply a separate record address for the result. Passing or returning a `form`, `class` or `object` by value has no general C structure ABI guarantee. N can split fields across registers even when the record occupies only 8 bytes in memory.

```n
form Pair { var a: int; var b: int; };
@extern { dot step(p: Pair) -> Pair; };
```

For this signature, the argument registers appear to the left of the arrow and the result registers to the right. The C column shows `Pair step(Pair p)` for `typedef struct { int a, b; } Pair;`. A `class` with the same two fields uses the same registers on the N side as a `form`.

| Target and C convention | N call | C call |
| --- | --- | --- |
| Linux x86-64 · System V AMD64 | `EDI, ESI → EAX, EDX` | `RDI → RAX` |
| Windows x64 | `ECX, EDX → EAX, EDX` | `RCX → RAX` |
| Linux ARM64 · AAPCS64 | `W0, W1 → W0, W1` | `X0 → X0` |
| Windows ARM64 | `W0, W1 → W0, W1` | `X0 → X0` |

For `a = 1` and `b = 2` the C function expects `0x0000000200000001` in one register. N supplies 1 and 2 separately. On return N reads the second field from a second register whose contents the C function can leave unspecified.

For a record of nine `i64` fields with the same function shape, N passes some fields in registers and the rest on the stack. For the result the caller provides a 72-byte buffer and passes its address as a hidden argument in `RDI` on Linux x86-64, `RCX` on Windows x64 and `X8` on both ARM64 targets. These examples describe two specific signatures. Size alone cannot determine the calling convention for a record.

<a id="neru-extern-varargs"></a>
### Variadic calls and printf

An ordinary `@extern` requires exactly the declared number of parameters. Declaring `dot printf(fmt: char*, ...) -> int;` produces error `2:03:01`. An extra or missing argument to a fixed signature gives `5:03:13` during a build. The spelling `int..4` occupies one position. A fixed declaration named `printf` does not enable C varargs rules such as promotion of `f32` to `double`. Calls to `curl_easy_setopt` and `curl_easy_getinfo` have special handling for two fixed arguments and one additional argument.

A short C wrapper handles both cases. In `bridge.c` the function `step_into` accepts two addresses and `print_int` calls `printf` with a known format.

```c
#include <stdio.h>

typedef struct { int a, b; } Pair;

static Pair step(Pair p) {
    p.a += 1;
    return p;
}

void step_into(const Pair *input, Pair *output) {
    *output = step(*input);
}

int print_int(int value) {
    return printf("%d\n", value);
}
```

Save the N program as `bridge.n`.

```n
form Pair { var a: int; var b: int; };
@extern {
    dot step_into(input: Pair*, output: Pair*) -> void;
    dot print_int(value: int) -> int;
};
dot main() -> sout {
    var p: Pair;
    var q: Pair;
    p.a = 20;
    p.b = 21;
    step_into(&p, &q);
    print_int(q.a + q.b);
    return 0;
};
```

On Linux, build both files from the project root.

```sh
clang -c bridge.c -o bridge.o
build/nlang -O4 --run bridge.n -Wl,bridge.o -o bridge
```

After the call, `p` holds 20 and 21 and `q` holds 21 and 21. The program prints 42 and exits with status 0.

<a id="neru-threads"></a>
## Multithreading

The program starts on its main thread. A regular function call runs on the calling thread. When creating a worker, the operating system receives a function address and an argument for that function. The scheduler may start the worker before the creation call returns.

<a id="neru-thread-storage"></a>
### Shared storage and lifetime

Each invocation has its own parameters and local variables. If two threads call the same function, each call has its own instance of `var x: int = 0;`. A global variable has one instance per process.

A pointer can give another thread access to a local variable. Passing `&data[0]` gives the worker a copy of the array’s starting address. A store through `data[2] = 7;` changes the third element of the original array. The address carries no element count. Agree on the size in advance or pass it along with the pointer.

1. Prepare the data before starting the worker. Initialize all fields and elements the worker will read.
2. Pass the address and check the result of creation. A failed creation leaves no worker to join.
3. Keep every object reachable through that address alive while the worker uses it, including nested buffers. Moving a block during reallocation can invalidate the address.
4. Successfully wait for every thread using the data. The caller can now read the result, free the block or leave the scope of the local array.

Returning from the entry function ends the worker. An address into its local storage becomes invalid. Store results in memory that will remain accessible to the recipient. Returning from `main` ends the process and its workers.

<a id="neru-thread-creation"></a>
### Starting and joining workers

Declare operating system functions with `@extern`. The `$target` directive selects the declaration for the target system.

| Step | Linux | Windows |
| --- | --- | --- |
| Create | `pthread_create(&id, null, worker, data)` returns 0 on success and stores the identifier for joining in `id` | `CreateThread(null, 0, worker, data, 0, null)` returns a handle or `null` on failure |
| Entry point | In the example `worker(data: int*) -> int*` returns a pointer or `null` | In the example `worker(data: int*) -> int` returns a 32-bit exit code |
| Wait | `pthread_join(id, null)` waits for termination, discards the result pointer and returns 0 on success | `WaitForSingleObject(handle, -1)` waits indefinitely. A return value of 0 for a thread handle indicates termination |
| Release | A successful `pthread_join` releases the joinable thread’s resources. Joining the same thread again is invalid | Call `CloseHandle(handle)` once after waiting. A nonzero result indicates success |

The example uses `char*` for the address of the entry function in the external interface. Pass the name `worker` without parentheses. The expression `worker(data)` immediately calls the function on the current thread. Match the entry function’s parameters and return type to the target system’s requirements.

A successful wait makes the terminated worker’s writes visible to the waiting thread. A failed wait or timeout leaves termination unconfirmed. Closing a Windows handle releases that handle while the thread may continue executing.

<a id="neru-thread-order"></a>
### Ordering accesses to data

Two threads can read initialized data concurrently. They can also modify distinct array elements independently. If accesses overlap in memory and at least one writes, order them through creation and joining, a common mutex or atomic operations. A data race involving ordinary reads and writes has no reliable result.

Suppose `counter` holds 5. Two threads execute `counter += 1;`. Both could read 5, compute 6 and write 6. Joining them afterward cannot recover the missing increment.

[Atomic operations](#stdlib-atom) act on one live `int` aligned to a 4-byte boundary. `atom::fetch_add(&counter, 1)` reads the previous value and adds one in a single indivisible operation. With two such calls, one worker receives 5, the other receives 6 and the final value is 7. Execution order determines which worker receives 5.

All `atom` operations have one total order consistent with the order of those calls in each thread. Separate calls to `load` and `store` leave a gap in which another thread may update the value. Use `compare_exchange` for a conditional replacement. On failure, read the current value again and recompute the desired result.

An atomic flag can publish data. Initialize `ready` to 0 before starting the threads. The producer fills a buffer and calls `atom::store(&ready, 1)`. The consumer reads the buffer after `atom::load(&ready)` returns 1 from that store. Before reusing the buffer, the producer must wait for the consumer to finish reading it. The ready flag confirms publication only.

<a id="neru-thread-locks"></a>
### Critical sections

When several values must change together, protect them with one [mutex](#stdlib-mutex). For example, update the sum and count of readings under the same lock when computing an average. A reader acquires that mutex, copies both values and releases it. The next successful acquisition sees writes made before the previous release.

A successful `mutex::lock(handle)` returns 0. For `mutex::try_lock(handle)`, 1 means acquired and 0 means busy. Enter the critical section only after successful acquisition. Call `mutex::unlock(handle)` on the owning thread on each exit path. After releasing the mutex, the same thread may acquire it again.

Reacquiring a mutex already held by the calling thread is invalid. When using several mutexes, acquire them in one consistent order across all threads. Before waiting for a worker, release any lock it needs to finish. Otherwise both threads may wait indefinitely for each other.

Call `mutex::destroy(handle)` after release once all users have finished and there are no waiters. Copies of the handle refer to the same object and all become invalid when it is destroyed.

<a id="neru-thread-status"></a>
### Current thread and readiness status

`@add("bsc/thread");` exposes `thread::current_id() -> int` and `thread::sleep_ms(ms: int) -> void`. The former returns the current thread’s operating system identifier. To wait for completion, keep the value supplied during creation. The latter pauses the calling thread for the requested number of milliseconds. Pass a nonnegative duration. The scheduler determines when the thread resumes, and a signal may interrupt a Linux sleep. The state of other threads remains unknown when the pause ends.

`@add("bsc/async");` exposes operations on integer status values. `pending()` returns 0, `ready()` returns 1, and `is_ready(s)` returns 1 for any nonzero `s` and 0 otherwise. `await_ready(s)` receives a copy of `s`, replaces 0 in that copy with 1 and immediately returns the result. Given `var s = async::pending();` followed by `var r = async::await_ready(s);`, `s` holds 0 and `r` holds 1. This calculation is independent of worker state.

<a id="neru-thread-example"></a>
### Two-thread example

Sum four readings in `data[1]` through `data[4]`. The cell `data[0]` holds the shared sum. The worker processes the first pair and the main thread processes the second. Each adds its result in a single atomic operation.

```n
@add("bsc/atom");
@add("bsc/io");

@extern { dot abort() -> void; };

$target("linux")
@extern("pthread") {
    dot pthread_create(id: usize*, attr: char*, entry: char*,
                       data: int*) -> int;
    dot pthread_join(id: usize, result: char*) -> int;
};

$target("windows")
@extern("kernel32") {
    dot CreateThread(attr: char*, stack: usize, entry: char*,
                     data: int*, flags: int, id: int*) -> char*;
    dot WaitForSingleObject(handle: char*, timeout: int) -> int;
    dot CloseHandle(handle: char*) -> int;
};

$target("linux")
dot worker(data: int*) -> int* {
    atom::fetch_add(data, atom::load(&data[1]) + atom::load(&data[2]));
    return null;
};

$target("windows")
dot worker(data: int*) -> int {
    atom::fetch_add(data, atom::load(&data[1]) + atom::load(&data[2]));
    return 0;
};

$target("linux")
dot collect(data: int*) -> int {
    var id: usize;
    if (pthread_create(&id, null, worker, data) != 0) { return 1; };
    atom::fetch_add(data, data[3] + data[4]);
    if (pthread_join(id, null) != 0) { abort(); };
    return 0;
};

$target("windows")
dot collect(data: int*) -> int {
    var handle: char* = CreateThread(null, 0, worker, data, 0, null);
    if (handle == null) { return 1; };
    atom::fetch_add(data, data[3] + data[4]);
    if (WaitForSingleObject(handle, -1) != 0) { abort(); };
    if (CloseHandle(handle) == 0) { return 2; };
    return 0;
};

dot main() -> sout {
    var data: int[5] = [0, 12, 14, 16, 18];
    var result: int = collect(&data[0]);
    if (result != 0) { return result; };
    io::out(atom::load(&data[0]));
    io::out_line();
    return 0;
};
```

On successful creation and completion the program prints `60`. If the worker adds first, the sum goes through `0 → 26 → 60`. The other order gives `0 → 34 → 60`. The array belongs to `main` and remains accessible until `collect` returns.

Exit code 1 indicates a failure to create the thread. Exit code 2 indicates a failure to close the Windows handle after waiting. If the wait itself fails, the example calls `abort()` because the worker might still access the array.

<a id="neru-example"></a>
## Worked example. Processing readings

The program computes the sum and mean of four readings, saves the result, changes one reading and repeats the calculation with a lower bound. Build [examples/readings.n](../examples/readings.n) from the project root.

```sh
build/nlang -O4 --run examples/readings.n -o readings
```

```n
// --==:: N Language. ::==--
// Module: N -> Examples -> readings

@add("bsc/io");
@add("bsc/mem");

form Summary {
    var sum: int;
    var count: int;
};

dot collect(data: int*, size: int, minimum: int = 0) -> Summary {
    var result: Summary;
    for (0...size as i) {
        var value: int = data[i];
        if (value < minimum) {
            continue;
        };
        result.sum += value;
        result.count += 1;
    };
    return result;
};

dot report(n: int) {
    io::out(n);
    io::out_line();
};

dot report(s: Summary) {
    io::out("sum=");
    report(s.sum);
    io::out("count=");
    report(s.count);
    if (s.count > 0) {
        io::out("mean=");
        report(s.sum / s.count);
    };
};

dot main() -> sout {
    var readings: int[4] = [12, 14, 16, 18];
    var data: int* = &readings[0];
    var all: Summary = collect(data, len(readings));
    var saved: mem::allocated<Summary> = mem::allocated<Summary>(all);
    if (!saved.is_initialized()) {
        return 1;
    };

    data[1] = 10;
    var selected: Summary = collect(data, len(readings), 12);
    var original: Summary* = saved.get();
    report(original[0]);
    report(selected);
    saved.release();
    return 0;
};
```

<a id="neru-example-trace"></a>
### From array to result

In `main` the array `readings` occupies 16 bytes. The pointer `data` gives access to the same four elements. The call `collect(data, len(readings))` passes the address and the number 4. The third parameter defaults to 0. The local `result` starts with two zeros. Both fields are `int` values, so `sum` starts at offset 0 and `count` at offset 4. The record occupies 8 bytes.

The range `0...size` excludes the upper bound. Each row shows the state after an iteration of the first call.

| `i` | `data[i]` | `result.sum` | `result.count` |
| ---: | ---: | ---: | ---: |
| 0 | 12 | 12 | 1 |
| 1 | 14 | 26 | 2 |
| 2 | 16 | 42 | 3 |
| 3 | 18 | 60 | 4 |

The function returns the record by value. `all` receives a copy and the lifetime of `result` ends. `mem::allocated<Summary>(all)` places another copy in a separate allocation. Allocation failure exits the program with status 1.

The assignment `data[1] = 10;` changes the second element of the array. In the second call `minimum` is 12. The condition `10 < 12` is true, so `continue` skips both additions for that element. The remaining values are 12, 16 and 18. The following diagram shows the state just before the first call to `report`.

```text
data ──────────> readings  [12, 10, 16, 18]
all                        {sum = 60, count = 4}
saved.storage ──┐
original ───────┴────────> {sum = 60, count = 4}
selected                   {sum = 46, count = 3}
```

<a id="neru-example-output"></a>
### Overload selection and output

Both `report` variants take one argument. The expression `original[0]` has type `Summary`. The `Summary` variant scores 4 and the `int` variant scores 0. The scores reverse for `report(s.sum)`. The number is printed with a newline. The call `report(selected)` follows the same steps. Division runs only for a positive `count`. Integer division discards the fraction in `46 / 3`.

```text
sum=60
count=4
mean=15
sum=46
count=3
mean=15
```

`saved.release()` frees the block containing the saved copy. Accessing `original[0]` afterward is invalid. The statement `return 0;` ends `main` and the lifetimes of its locals.

<a id="stdlib"></a>
## Standard library

The standard library consists of *N Library* (`nlib`) and *Basic N Library* (`bscnlib`, or `bsc`). The compiler loads them from `n/` and `bsc/` in the selected standard library root. In a normal installation that root is `stdlib/`. Use `--stdlib-dir` to choose a different root.

<a id="stdlib-nlib"></a>
### N Library · `nlib`

The compiler preloads the `.n` files in `n/` in filename order before processing the entry module. The following names are available unqualified. For example, `TYPE_INT_BITS` and `len("Neru")` can be used directly in an entry file.

| Source | Public API |
| --- | --- |
| `n/types.n` | Constants giving widths in bits. `TYPE_BOOL_BITS` is 1, `TYPE_CHAR_BITS` is 8, `TYPE_INT_BITS`, `TYPE_I32_BITS` and `TYPE_F32_BITS` are 32, and `TYPE_I64_BITS` and `TYPE_F64_BITS` are 64. The compiler defines the primitive types. |
| `n/error.n` | `err(text: char*)` and `err(value: int)` print a line to standard error and return zero. Pass NUL-terminated text or an integer, which prints in decimal. |
| `n/memory.n` | `kill(ptr: char*)` passes a pointer to C `free` and returns zero. Pass `null` or the base address of a live block from a compatible allocator. `kill(value: int)` returns zero without touching memory. |
| `n/string.n` | `len(text: char*)` and `length(text: char*)` return the byte count before the first NUL as `int`. Pass a readable NUL-terminated sequence whose length fits in `int`. For a named local or global fixed array, the compiler returns the array’s element count. |
| `n/ops.n` | Declares `->` and `?->`. The default `CAST_FALLBACK` is `err`, which reports an error and returns zero. To select another handler use `@!def CAST_FALLBACK: auto = myFallback;`. |

<a id="stdlib-bsc"></a>
### Basic N Library · `bsc`

Import individual modules with `@add("bsc/name");` or a group with `@add("bsc/all");`. The ordinary modules expose one namespace each. The `bsc/all` row lists the 16 namespaces included in the group. Import `bsc/web`, `bsc/time`, `bsc/thread` and the platform adapters individually.

For example, `@add("bsc/str");` exposes `str::len`. An alias binding such as `const local var { text = @add("bsc/str") };` exposes it as `text::len`. String APIs take NUL-terminated byte strings unless a specific function describes a different input. String indexing and length count bytes, including in UTF-8 text.

This example imports two modules directly and gives the third an alias. It prints 3 followed by a newline.

```n
@add("bsc/io");
@add("bsc/str");
const local var { numeric = @add("bsc/math") };

dot main() -> sout {
    if (str::starts_with("Neru", "Ne") == 0) { return 1; };
    io::out(numeric::mod_floor(-9, 4));
    io::out_line();
    return 0;
};
```

These modules are provided for the compiler's Windows and Linux targets. See the individual module for platform dependencies.

| Module | Public API and contract |
| --- | --- |
| `bsc/io` | `out(int)` and `out(char*)` write to standard output. `out(int)` prints the decimal value from `-2147483648` to `2147483647` without a trailing newline. `outln(char*)` and `puts` append a newline. `out_char` and `putchar` write a byte, and `out_line` writes a newline. `getchar` reads a byte as an integer or returns the C end-of-file value. `strlen` counts bytes before NUL. See console details below for the rest of the module. |
| `bsc/str` | `len` counts bytes. `is_empty` and `eq` test strings. `cmp` returns a negative, zero or positive result in byte order. `copy`, `ncopy` and `cat` write to a caller-supplied buffer. `find_char` returns a borrowed pointer into the input or `null`. See [String search](#stdlib-string-search) for substring and byte queries. |
| `bsc/mem` | `alloc` and `allocated` return raw heap pointers for a byte count. `allocated<T>` stores a supplied value in owned heap storage and tracks whether initialization succeeded. `UNallocated<T>` reserves backing storage when `allocate(value)` is called. `zalloc` zeroes a fresh allocation and currently assumes allocation succeeds. Release owned blocks with `release` (`freed`). `fill` assigns a byte value, `copy` copies disjoint byte regions, `move` permits overlap, and `cmp` compares byte regions. |
| `bsc/fs` | `open(path, mode)` returns an owned C file handle or `null`. Close an opened handle once with `close`. `write_text` and `read_line` use C stdio. `read_line(buf, n, f)` needs space for `n` bytes and returns `buf` on success or `null` on end-of-file or error. `read` and `write` return item counts. `remove_file` and `rename_file` return zero on success. See [Stream status](#stdlib-stream-status) for flush and read indicators. |
| `bsc/proc` | `run` passes a command to the system shell and returns the C runtime status. `run_ok` returns 1 for status zero and 0 otherwise. `quit` exits the process. `env` returns a borrowed environment string or `null`. |
| `bsc/math` | Integer `abs`, `min`, `max`, `clamp`, `sign`, `pow_int`, `gcd`, `lcm`, `is_even` and `is_odd`. Supply ordered bounds to `clamp` and keep arithmetic within the `int` range. `pow_int` returns zero for a negative exponent. See [Numeric utilities](#stdlib-numeric) for floating-point helpers and positive-divisor remainders. |
| `bsc/hmath` | Legacy integer `pow_int` and `gcd`. Supply nonnegative operands to `gcd`. `pow_int` returns 1 for an exponent of zero or less. |
| `bsc/bits` | Integer bit operators as functions `and_`, `or_`, `xor_`, `not_`, `shl` and `shr`. Supply a shift count from 0 to 31. |
| `bsc/bdata` | Integer offset arithmetic (`offset`, `span_bytes`, `end_offset`, `ptr_at`, `advance`, `fill_sum`) and range utilities (`in_range`, `clamp_index`, `is_empty`, `last_index`, `fits_range`). `ptr_at` computes an integer from an integer base. Use `clamp_index` on nonempty ranges and keep intermediate arithmetic within the `int` range. |
| `bsc/async` | Value helpers `pending` (0), `ready` (1), `is_ready` (1 for nonzero status), and `await_ready` (maps 0 to 1, passes other values through). The current module operates on a local status value. |
| `bsc/time` | `ticks` returns C runtime clock ticks. `ms` and `now_us` give readings in milliseconds and microseconds from platform clocks. Subtract readings from the same function for elapsed time. `sleep_ms` and `sleep` take a nonnegative millisecond duration. |
| `bsc/thread` | `sleep_ms` pauses the current thread for a given nonnegative duration in milliseconds. A signal can interrupt sleep on Linux. `current_id` returns its OS thread identifier. |
| `bsc/atom` | Sequentially consistent atomic operations on an aligned `int*`: `load`, `store`, `exchange`, `fetch_add` and `compare_exchange`. The caller owns and keeps the backing integer alive. `compare_exchange` returns whether the value matched and stores the desired value on success. |
| `bsc/mutex` | `create`, `lock`, `try_lock`, `unlock` and `destroy` manage a native exclusive mutex on Linux and Windows. `try_lock` returns 1 when acquired, 0 when busy and −1 for a null handle or error. Destroy each successfully created handle once. |
| `bsc/dim` | Borrowed `Space`, `Vector`, `Matrix` and `Tensor` views, shape/index helpers, checked element pointers, `vector_dot` and `matrix_multiply`. Numeric buffers use `f64`; shape extents and coordinates use `int`. |
| `bsc/hash` | [Noncryptographic hashes and checksums](#stdlib-hash) over byte buffers. |
| `bsc/rng` | [Deterministic pseudorandom generators](#stdlib-rng) with caller-owned state. |
| `bsc/alg` | [Algorithms](#stdlib-alg) for integer buffers and Monte Carlo estimation. |
| `bsc/web` | [Experimental network module](#stdlib-web) for HTTP, FTP, WebSocket and IPv4 UDP. Import it separately to link libcurl. |
| `bsc/all` | Imports `io`, `str`, `mem`, `bits`, `fs`, `proc`, `math`, `hmath`, `bdata`, `async`, `atom`, `mutex`, `dim`, `hash`, `rng` and `alg` together. A direct import exposes these namespaces. An alias nests them, for example `base::str::len`. |

<a id="stdlib-mem"></a>
#### Heap-backed values · `bsc/mem`

`allocated<T>` and `UNallocated<T>` are generic class templates. Construction of `allocated<T>` takes a complete `T` value, allocates storage for it, and copies the value into that storage. `is_initialized()` reports whether that operation succeeded. `get()` returns a pointer to the stored value or `null`. `release()` frees the block, clears the wrapper state and returns 1, or returns 0 when the wrapper has no block.

`UNallocated<T>()` starts without backing storage for its `T`. Call `allocate(value)` when storage is needed. It returns `true` after storing the supplied value, or `false` if allocation fails or the wrapper already owns a block. `is_allocated()`, `get()` and `release()` provide the corresponding state, pointer and cleanup operations. Both wrappers require explicit `release()` for their heap block. The wrapper itself is an ordinary local value.

```n
const local var { memory = @add("bsc/mem") };

dot main() -> sout {
    var owned: memory::allocated<int> = memory::allocated<int>(42);
    if (!owned.is_initialized()) { return 1; };
    var value: int* = owned.get();
    var valid = value != null && value[0] == 42;
    owned.release();
    if (!valid) { return 2; };

    var deferred: memory::UNallocated<int> = memory::UNallocated<int>();
    if (deferred.get() != null || !deferred.allocate(73)) { return 3; };
    var stored: int* = deferred.get();
    var status: int = stored != null && stored[0] == 73 ? 0 : 4;
    deferred.release();
    return status;
};
```

`alloc(size)` and `allocated(size)` allocate an untyped byte block and return `char*`. `allocated` is the explicit byte-count API. `allocated<T>` names the typed class template. `release` and `freed` accept raw heap pointers. `zalloc(size)` currently assumes allocation succeeds before calling `memset`.

Both types release the block through an explicit `release()`. Copying a wrapper copies its address. Release through one owner, then stop using copies and pointers from `get()`. A repeated `allocate(value)` returns `false` and keeps the previous block. An empty wrapper stays empty on allocation failure. Pass a positive byte count for raw blocks. `alloc` and `allocated(size)` can return `null`. `zalloc` calls the zeroing operation without checking the allocation result.

<a id="stdlib-atom"></a>
#### Atomic operations · `bsc/atom`

The module implements sequentially consistent operations on the caller's `int` storage. The pointer must be valid, remain alive for each operation and satisfy the alignment requirement of `int`. `fetch_add` returns the previous value. `compare_exchange(slot, expected, desired)` replaces the slot with `desired` when the slot equals `expected`, then returns `true`; it returns `false` when the comparison fails.

```n
const local var { atomics = @add("bsc/atom") };

dot increment(counter: int*) -> int {
    return atomics::fetch_add(counter, 1) + 1;
};
```

Addition in `fetch_add` wraps modulo 2³². `compare_exchange` is strong and succeeds whenever the comparison at the atomic operation matches.

<a id="stdlib-mutex"></a>
#### Mutual exclusion · `bsc/mutex`

`create()` returns a native mutex handle or `null` if creation fails. `lock(handle)` waits until the mutex is acquired. `try_lock(handle)` returns 1 when it acquires the mutex, 0 when the mutex is busy and −1 for a null handle or system error. `unlock(handle)` releases the lock. `destroy(handle)` destroys and releases a successfully created handle. A successful `lock` or `unlock` returns 0. Always destroy the handle after use, and only unlock a mutex held by the calling thread.

The implementation uses pthread mutexes on Linux and exclusive SRW locks on Windows. The handle is an opaque `char*` owned by the module until `destroy`.

Unlock a mutex on its owning thread. The same thread can acquire it again after release. The library checks for a `null` handle. A successful `destroy` invalidates the handle. On Linux a failed `destroy` leaves the block allocated. Resolve the failure before retrying.

<a id="stdlib-dim"></a>
#### Spaces and numeric views · `bsc/dim`

The dimension module describes row-major views over caller-owned buffers. `Space` contains an `int*` extent array and a rank. A rank-zero space represents one scalar element, a zero extent makes the space empty, and invalid or overflowing shapes produce −1 from `space_size`. `space_index` returns a zero-based row-major offset or −1 for an invalid shape or out-of-bounds coordinate. The extent and coordinate arrays each contain `rank` integers.

`Vector` and `Matrix` refer to `f64` buffers. `vector_at` and `matrix_at` return a pointer to a valid element or `null`. `matrix_size` returns the element count, 0 for an empty matrix and −1 for invalid dimensions, capacity or storage. `Tensor` combines an `f64*`, a `Space` and the buffer capacity in elements. `tensor_at` returns a pointer for a valid coordinate or `null`.

`vector_dot(a, b, result)` requires equal lengths and a valid output pointer. It writes the dot product to `result[0]` and returns 1 on success or 0 for invalid inputs. `matrix_multiply(a, b, result)` computes row-major matrix multiplication, requires compatible dimensions and sufficient capacities, and returns 1 on success or 0 for invalid inputs. The result buffer must not overlap either input buffer. Views borrow their buffers, so keep each backing array and each shape array alive for every view operation.

`capacity` counts `f64` elements. Pass the result to `matrix_multiply` as a `Matrix` with the left matrix's row count and the right matrix's column count. For 2 × 3 and 3 × 4 inputs, the result is 2 × 4 and needs room for at least eight elements. A zero-length axis makes a shape empty. Extent and coordinate arrays each contain `rank` elements.

<a id="stdlib-hash"></a>
#### Hashes and checksums · `bsc/hash`

Pass a readable byte buffer as `data: u8*` and its nonnegative length as `size: int`. A length of zero permits `null`. Every byte in the range is included, including embedded zeros.

| Function | Result |
| --- | --- |
| `fnv1a32`, `fnv1a64` | FNV-1a as `u32` or `u64`. |
| `djb2` | The additive DJB2 hash as `u32`. Starts at 5381 and multiplies by 33 before adding each byte. |
| `crc32` | CRC-32/ISO-HDLC as `u32` with reflected polynomial `0xEDB88320`, all-one initial value and all-one final XOR. |
| `adler32` | Adler-32 as `u32` with modulus 65521 and initial sums 1 and 0. |

Use these functions for hashing and checksums where cryptographic guarantees are unnecessary.

<a id="stdlib-rng"></a>
#### Pseudorandom generators · `bsc/rng`

Pass a writable pointer to initialized state. Each generator consumes and updates that state. Reuse the same initial state and sequence of calls to reproduce a stream. Give independent users separate state. These generators are for simulation and other noncryptographic uses.

| Function | Result |
| --- | --- |
| `xorshift32(state: u32*)` | The new `u32` state after the 13, 17 and 5 bit shifts. A zero input uses 2463534242 as the seed. |
| `lcg32(state: u32*)` | The new `u32` state, computed as `state[0] * 1664525 + 1013904223` modulo 2³². |
| `splitmix64(state: u64*)` | The `u64` value produced by mixing the advanced state. The state stores the advanced value before mixing. |
| `bounded(state: u32*, limit: int)` | An `int` in `[0, limit)` from `lcg32` with rejection sampling. A nonpositive limit returns −1 and leaves state unchanged. |
| `unit_f64(state: u32*)` | The next `xorshift32` output divided by 2³² as `f64` in `[0, 1)`. |

<a id="stdlib-alg"></a>
#### Algorithms · `bsc/alg`

For buffer operations pass `data: int*` and a nonnegative element count `size: int`. The first `size` elements must be readable and must be writable for operations that change them. A zero count permits `null`. Indices start at zero.

| Function | Effect |
| --- | --- |
| `reverse(data, size)` | Reverses the buffer in place. |
| `insertion_sort(data, size)` | Sorts in ascending order in place. Insertion sort is stable and takes O(n²) time in the worst case. |
| `heap_sort(data, size)` | Sorts in ascending order in place in O(n log n) time. Heap sort is unstable. |
| `lower_bound(data, size, value)` | In an ascending buffer, returns the first index with an element at least `value`, or `size`. |
| `binary_search(data, size, value)` | In an ascending buffer, returns the first index equal to `value`, or −1. |
| `unique_sorted(data, size)` | Compacts an ascending buffer in place and returns the length of the distinct prefix. Use that prefix as the result. |
| `shuffle(data, size, state: u32*)` | Applies Fisher–Yates in place using `rng::bounded`. Pass writable, initialized state separate from the buffer. |
| `monte_carlo_pi(state: u32*, samples: int)` | Estimates π as `f64` from `samples` points in the unit square generated by `rng::unit_f64`. Each point consumes two draws. A nonpositive sample count returns 0.0 and leaves state unchanged. |

<a id="stdlib-web"></a>
#### Experimental network module · `bsc/web`

**Experimental.** Import `web.n` with `@add("bsc/web");`. Link against a target build of libcurl that provides the WebSocket API introduced in 7.86.0. Windows links Winsock for UDP. The protocol features available at run time depend on how libcurl was built. The API can change while experimental. The WebSocket behavior below was tested with libcurl 8.14.1.

To run the local interoperability test, configure CMake with `-DNLANG_TEST_WEB=ON`. It requires Python 3, the `openssl` command and libcurl. After building, run `ctest --test-dir build -R e2e_stdlib_web --output-on-failure`. It exercises HTTP/1.1, HTTPS, FTP, explicit FTPS, WS, WSS and IPv4 UDP. HTTP/3 needs a separate QUIC endpoint.

Call `web::init()` before using HTTP, FTP or WebSocket and check for zero. Match each successful initialization with `web::cleanup()` after the corresponding transfers and connections have finished. UDP sockets have a separate lifetime. URLs and file paths in these functions are NUL-terminated byte strings.

The curl transfer and open functions take a positive `timeout_ms: int`. It bounds a transfer or the opening handshake, respectively. TLS connections require TLS 1.2 or later. The optional last argument `ca_file: char* = null` selects a PEM file with trusted CA certificates. With `null` libcurl uses its configured trust store. TLS certificate and hostname verification follow libcurl's enabled defaults. [libcurl certificate options](https://curl.se/libcurl/c/CURLOPT_CAINFO.html).

<a id="stdlib-web-transfers"></a>
##### HTTP, HTTP/3 and FTP

| Function | Requests and URLs |
| --- | --- |
| `http_get(url, timeout_ms, output, capacity, received, status)` | GET over `http://` or `https://`. libcurl selects the HTTP version. |
| `http_post(url, body, size, timeout_ms, output, capacity, received, status)` | POST over `http://` or `https://`. Pass a nonnull `body: char*` with `size: int` readable bytes, including any embedded zeros. A zero length sends an empty body. libcurl's default POST content type is `application/x-www-form-urlencoded`. |
| `http3_get(url, timeout_ms, output, capacity, received, status)` | GET over HTTP/3 only, using `https://`. Requires libcurl 7.88.0 or newer with HTTP/3 support. QUIC negotiates TLS 1.3 or later with ALPN `h3`. A server offering only HTTP/1.1 or HTTP/2 causes the request to fail. |
| `ftp_get(url, timeout_ms, output, capacity, received, status)` | File retrieval via `ftp://` or implicit TLS via `ftps://`. The `ftp://` form uses ordinary FTP. |
| `ftps_get(url, timeout_ms, output, capacity, received, status)` | File retrieval from an `ftp://` URL using explicit TLS. libcurl tries `AUTH TLS` first. Both the control connection and the data connection require TLS. |

Supply a writable `output: char*` with `capacity: usize` bytes, and writable `received: usize*` and `status: int*` values. Zero capacity permits `null` for `output`. The buffer receives payload bytes without an added NUL terminator. `received[0]` counts stored bytes. `status[0]` holds the HTTP status or the last FTP reply code when available, or zero when unavailable. A valid HTTP error response can return zero from the function, so check `status[0]` separately. HTTP redirects are returned to the caller.

The result is zero on a completed libcurl transfer, −1 for invalid arguments, −2 if the transfer handle could not be created, or a libcurl error code. If a body chunk exceeds remaining capacity, the transfer fails with `CURLE_WRITE_ERROR` (23). A failed transfer can leave earlier chunks in the output buffer.

Protocol references are [HTTP semantics · RFC 9110](https://www.rfc-editor.org/rfc/rfc9110), [HTTP/2 · RFC 9113](https://www.rfc-editor.org/rfc/rfc9113), [HTTP/3 · RFC 9114](https://www.rfc-editor.org/rfc/rfc9114), [FTP · RFC 959](https://www.rfc-editor.org/rfc/rfc959) and [explicit FTP over TLS · RFC 4217](https://www.rfc-editor.org/rfc/rfc4217).

<a id="stdlib-web-websocket"></a>
##### WebSocket

`ws_open(url, timeout_ms, status)` upgrades a `ws://` or `wss://` connection and returns an opaque `char*` handle or `null`. Its `status: int*` receives zero, −1 for invalid arguments, −2 if handle creation fails, or the libcurl error code. Keep the handle alive until its final `ws_close(handle)`.

`ws_send(handle, data, size, sent, flags)` sends bytes from `data: char*` of length `size: usize`. On success, check `sent: usize*` for progress. If only part of the frame was sent, pass the unsent suffix with the same flags on the next call. Set a frame type using `ws_text`, `ws_binary`, `ws_close_frame`, `ws_ping` or `ws_pong`. For a text or binary message spanning multiple frames, combine its type with `ws_cont` on every frame that has another frame following it. Use a valid UTF-8 payload for text messages. Check received text for valid UTF-8 after assembling the complete message.

`ws_receive(handle, data, size, received)` reads a piece of a frame into a writable buffer of positive `size: usize`. It reports the byte count through `received: usize*`. Use `ws_receive_frame(handle, data, size, received, frame)` to copy metadata into a writable `web::WsFrame*` on success. Its fields are `flags: u32` for the frame type and continuation bit, `offset: i64` for the chunk's position in the frame, and `bytes_left: i64` for the unread bytes in that frame. A frame may require several reads. A nonzero `bytes_left` signals more bytes in the current frame. The last chunk of a data message has `bytes_left == 0` and a clear `ws_cont` bit. Handle any intervening control frames separately. [libcurl frame reception](https://curl.se/libcurl/c/curl_ws_recv.html).

Send and receive return −1 for invalid arguments and otherwise return a libcurl result. On `CURLE_AGAIN` (81), wait for the socket to become ready and retry the same operation. For a send retry, use the same data and length. [libcurl frame transmission](https://curl.se/libcurl/c/curl_ws_send.html).

Each Ping, Pong or Close must fit in one frame with at most 125 payload bytes. libcurl replies to Ping automatically. For an orderly shutdown, exchange Close frames before releasing the handle with `ws_close`. On receiving Close, send a Close reply if you have yet to send one. Stop sending data frames once you send Close. Validate any nonempty Close payload as a two-byte status code in network byte order followed by an optional UTF-8 reason. [WebSocket · RFC 6455](https://www.rfc-editor.org/rfc/rfc6455) · [libcurl WebSocket API](https://curl.se/libcurl/c/libcurl-ws.html).

<a id="stdlib-web-udp"></a>
##### UDP

`udp_open()` returns an IPv4 datagram socket as `isize`, or −1 on failure. `udp_bind(handle, ip, port)` binds a local IPv4 address and port. Supply a NUL-terminated IPv4 address such as `"127.0.0.1"`. Both `udp_bind` and `udp_send` reject `"255.255.255.255"`. The address `"0.0.0.0"` binds all local interfaces and port zero lets the system choose a port. An explicit port ranges from 1 to 65535. `udp_bind` and `udp_close` return zero on success and −1 on failure. Close each opened socket once.

`udp_send(handle, ip, port, data, size)` takes a destination port from 1 to 65535 and a readable nonnull buffer for 0 to 65507 bytes. `udp_receive(handle, data, capacity)` blocks for a datagram and requires a writable buffer with positive capacity. Send and receive return a byte count or −1 on failure. A zero byte count is valid for an empty datagram. The receive function returns the payload and discards the sender’s address and port. Give it enough space for the full datagram. Linux can truncate a datagram to the buffer size, while Winsock reports a receive error when the datagram does not fit. UDP provides no delivery or ordering guarantee. [UDP · RFC 768](https://www.rfc-editor.org/rfc/rfc768).

<a id="stdlib-string-search"></a>
#### String search · `bsc/str`

Search takes non-null NUL-terminated arguments and matches bytes with case sensitivity. Indices start at zero. An empty pattern matches at the start for search and at the applicable end for a prefix or suffix test.

| Signature | Result |
| --- | --- |
| `starts_with(text: char*, prefix: char*) -> int` | 1 when the string starts with the prefix, otherwise 0 |
| `ends_with(text: char*, suffix: char*) -> int` | 1 when the string ends with the suffix, otherwise 0 |
| `contains(text: char*, needle: char*) -> int` | 1 when the substring is present, otherwise 0 |
| `find(text: char*, needle: char*) -> char*` | Borrowed pointer to the first match, or `null` |
| `find_char(s: char*, c: int) -> char*` | Borrowed pointer to the first occurrence of the low byte of `c` in `s`, or `null`. A search for `c = 0` returns the address of the terminator. |
| `index_of(text: char*, needle: char*) -> isize` | Byte index of the first match, or −1 |
| `count_char(text: char*, byte: char) -> int` | Number of occurrences before the terminator. Counting `'\0'` yields 0. The count must fit in `int`. |

Allow space for the terminating NUL when using `str::copy` or `str::cat`. `str::ncopy(dst, src, n)` requires `n >= 0` and space for `n` bytes. It pads a shorter source with NUL and can leave a truncated destination unterminated. These writes require disjoint source and destination regions. Keep the original string alive while using a pointer from `str::find` or `str::find_char`. Only release the original block if you own it. `proc::env` similarly returns a borrowed pointer.

<a id="stdlib-numeric"></a>
#### Numeric utilities · `bsc/math`

| Signature | Result |
| --- | --- |
| `mod_floor(v: int, divisor: int) -> int` | Remainder in `[0, divisor)` for a positive divisor. Returns 0 for a nonpositive divisor. |
| `abs_f64(x: f64) -> f64` | Absolute value. Either signed zero becomes positive zero. |
| `min_f64(a: f64, b: f64) -> f64`, `max_f64(a: f64, b: f64) -> f64` | Smaller or larger argument respectively. Both return `a` if the comparison is equal or unordered. |
| `clamp_f64(v: f64, lo: f64, hi: f64) -> f64` | Values below or above the ordered bounds are replaced by the corresponding bound. All other values are returned unchanged. |
| `lerp(a: f64, b: f64, t: f64) -> f64` | Linear interpolation with `f64` rounding for finite inputs. Returns `a` at 0 and `b` at 1. Finite `t` outside `[0, 1]` extrapolates. |

<a id="stdlib-stream-status"></a>
#### Stream status · `bsc/fs`

The following functions require a live file handle. A stream's status flags remain set when queried.

| Signature | Result |
| --- | --- |
| `flush(f: char*) -> int` | Sends pending C stream output to the underlying file and leaves the handle open. Use an output stream or an update stream whose last operation was output. Returns 0 on success and nonzero on failure. |
| `at_end(f: char*) -> int` | 1 after a read encounters end-of-file, otherwise 0 |
| `has_error(f: char*) -> int` | 1 when the stream's error flag is set, otherwise 0 |

After a `null` result from `read_line`, use the flags to distinguish end-of-file from an error. `flush` drains C stream buffers. Disk durability requires synchronization beyond that buffer.

Use `n >= 2` with `read_line`. Each call reads up to `n - 1` bytes and keeps the newline if it reads one. Long lines arrive in chunks. A successful read returns a final chunk even without a newline. Check `at_end` and `has_error` separately. `bsc/fs` has no flag-reset function.

<a id="stdlib-console"></a>
#### Console details

`io::size.get(io::width)` and `io::size.get(io::height)` query terminal dimensions with an 80 × 25 fallback. `io::send(fd, text)` writes a string and returns the byte count or a Linux write error. Linux uses the supplied descriptor. Windows uses standard error for descriptor 2 and standard output otherwise. `io::def::id` contains `STD_INPUT` (0) and `STD_OUTPUT` (1). `io::enable_ansi()` enables virtual terminal processing when the Windows console supports it. Linux passes output bytes directly to the terminal.

`io::kin::poll()` returns 0 when no key is available. Windows maps arrow keys to the byte values for `w`, `a`, `s` and `d`. Linux reads one byte at a time. `io::bout(buf, columns, rows)` reads a rectangular buffer of at least `columns * rows` bytes and writes its rows to the terminal. Passing a nonpositive dimension queries that dimension. `io::bout(buf)` uses 80 × 25. The optional `flush` argument currently has no effect. The current `io::buffer()` returns an empty string and `io::stream(fd)` returns the descriptor unchanged.

On Linux, `io::send` returns the written byte count or −1 on error. On Windows, it returns the byte count from `WriteFile` and discards its success status. On Linux, a NUL input byte produces the same `0` as no input.

<a id="stdlib-platforms"></a>
#### Platform adapters

| Module | Intended target and public API |
| --- | --- |
| `bsc/lxapi` | Linux. Process IDs `pid` and `ppid`, user IDs `uid` and `euid`, group IDs `gid` and `egid`, and `sleep_s` in seconds. |
| `bsc/winapi` | Windows. Process and thread IDs `pid` and `tid`, `last_error` for the current thread, `sleep_ms` in milliseconds, and `tick_count` (32-bit milliseconds since boot, wraps after about 49.7 days). |
| `bsc/macapi` | Source-level macOS adapter with `pid` and `ppid`. The compiler's supported target list covers Windows and Linux. |

<a id="neru-build-and-run"></a>
## Build and run

Here is a complete program using primitive values and expressions. It exits with 0 when the calculation is correct. Save it as `basics.n` to try it with the commands below, replacing `hello.n` with `basics.n`.

```n
dot main() -> sout {
    const var base: int = 6;
    var total = base * 7;
    return total == 42 ? 0 : 1;
};
```

Install CMake 3.25+, a C++20 compiler, and LLVM 18+ with the X86 and AArch64 backends. Linux builds also use Ninja and Clang. On Windows, install Visual Studio 2022 with the C++ tools for your host architecture and the Windows SDK. Run these commands from the repository root.

| Host | Build and test | Compiler |
| --- | --- | --- |
| Linux | `bash build.sh debug --test` | `build/nlang` |
| Windows PowerShell | `.\build.ps1 -Config debug -Test` | `build/Debug/nlang.exe` |

The scripts accept the `NLANG_LLVM_ROOT` environment variable. For a direct CMake build, pass `-DLLVM_DIR=/path/to/llvm/lib/cmake/llvm` or `-DNLANG_LLVM_ROOT=/path/to/llvm` when configuring. Use `-DNLANG_FETCH_LLVM=OFF` if you want CMake to require a local installation. The default allows a source-build fallback.

```sh
cmake --preset linux-debug -DNLANG_LLVM_ROOT=/path/to/llvm \
    -DNLANG_FETCH_LLVM=OFF
cmake --build --preset linux-debug
```
Build scripts and presets share the `build/` directory, so configure a clean build directory when changing host generator or architecture.

Save this as `hello.n`.

```n
@add("bsc/io");

dot main() -> sout {
    io::outln("Hello, N!");
    return 0;
};
```

```sh
build/nlang --check hello.n
build/nlang --run hello.n -o hello
```

```powershell
.\build\Debug\nlang.exe --check hello.n
.\build\Debug\nlang.exe --run hello.n -o hello.exe
```

The program prints `Hello, N!` and exits with 0. `@add` makes the standard `io` namespace available, `dot` introduces the `main` function, `sout` supplies its exit status type, and the final `;` marks the end of the declaration. It is optional after an ordinary function body.

To configure a preset in a separate directory, set `-B`. For example, on Linux run `cmake --preset linux-debug -B build-linux-debug -DNLANG_FETCH_LLVM=OFF`, then `cmake --build build-linux-debug`. This puts the executable at `build-linux-debug/nlang`.

<a id="neru-compiler"></a>
## Compiler

| Step | What happens |
| --- | --- |
| 1 · Source and plugins | Read the file, apply requested plugin expansions, then lex and parse it. |
| 2 · Modules | Preload `nlib`, resolve imports, apply exports and platform declarations. |
| 3 · Semantics | Resolve names, check types, and run ForwardCheck on the source program. |
| 4 · Lowering | Simplify the AST and lower to LLVM IR. Prepare and verify the IR, including canonicalization for analysis. |
| 5 · LLVM analysis and optimization | Run ACEC, apply PostProcess at the requested optimization level, then run ACEC again on the resulting module. |
| 6 · Output | Emit IR or an object, or link an executable with the configured driver. On Linux, with PostProcess enabled and no `-Wl,` or `--link-arg` options, the driver adds `--as-needed` after explicitly requested libraries. On Windows x64/MSVC, eligible programs get a compact-link attempt with normal linking as fallback. |

ForwardCheck, ACEC and PostProcess are enabled by default. ForwardCheck detects problems such as known null accesses, out-of-bounds accesses and illegal pointer lifetimes. ACEC checks LLVM memory operations, allocation lifetimes and selected synchronization patterns. The passes report errors for proven failures and warnings for some ambiguous paths within their analysis. A clean build does not certify memory or thread safety.

| Flag | Effect |
| --- | --- |
| `--dump-tokens`, `--dump-ast` | Inspect lexing or parsing of the entry source after plugin expansion. |
| `--check` | Parse, resolve imports, check types and run ForwardCheck. Stops before LLVM emission. |
| `--emit-llvm`, `-c` / `--emit-obj` | Write LLVM IR or an object instead of linking. |
| `--run`, `-o FILE` | Execute a native build, or choose the output path. |
| `-O0` … `-O4` | Default `-O0`. Levels 1–3 select LLVM's matching optimization pipelines. Level 4 adds loop unrolling and shortens dependencies between successive integer operations of the form `a * x + b` with constant coefficients. Bare `-O` selects level 2. |
| `--no-forward-check`, `--no-acec`, `--no-postprocess` | Skip the corresponding pass. The positive options re-enable them. Disabling PostProcess also skips the compact-link attempt while retaining IR preparation and verification. |
| `-I DIR` / `--include-dir DIR`, `--stdlib-dir DIR` | Add a module search path or override the standard library root. |
| `--target TRIPLE`, `--cc DRIVER` | Select the target and linker driver. |
| `-L DIR`, `-l LIB`, `-Wl,ARG`, `--link-arg ARG` | Pass library search paths, libraries and arguments to the linker driver. `--link-dir` and `--link-lib` are long forms. |
| `-p FILE_OR_NAME`, `-P PATH` | Load a plugin, add a search directory or load a library by path. Long forms are `--plugin` and `--plugin-dir`. |
| `--color=auto\|always\|never`, `--no-color` | Control ANSI colors. Auto uses a capable terminal and honors nonempty `NO_COLOR` and `TERM=dumb`. |
| `-g`, `-v` / `--verbose` | Pass the debug flag to the linker driver or show commands. |
| `-DNAME[=VALUE]` | Parsed as an experimental compiler option. Source names still come from source declarations. Use `@def` in source for compiler-defined names. |
| `--version`, `--help` / `-h`, `--llvm-selftest` | Print version or help, or check the LLVM backend. |

Default outputs are beside the input. IR uses `.ll`, objects use `.o` on Linux and `.obj` on Windows, executables use no extension on Linux and `.exe` on Windows. A module with no `main` produces an object by default. The host target is the default. Supported targets are `x86_64-unknown-linux-gnu`, `aarch64-unknown-linux-gnu`, `x86_64-pc-windows-msvc` and `aarch64-pc-windows-msvc`. Cross-target object output needs the LLVM backend. Cross-target executable linking also needs the target system libraries, CRT and a suitable link toolchain.

Compiler exit statuses are 0 for success, 1 for compilation, emission or link failure, and 2 for command-line, input-file or plugin-loading failures. When `--run` starts the native program, the driver returns the program’s status, including nonzero values.

A relative `-o FILE` is resolved against the working directory. A successful `--run` leaves the built file. With no `main`, the driver warns, writes an object and returns 0 if emission succeeds. Failure to load an import returns 1. Failure to read the entry file named on the command line returns 2.

`--dump-tokens` and `--dump-ast` exit after printing the entry source representation, after plugin expansion and before imports are loaded. `--emit-llvm` and `-c` use the shared LLVM pipeline and stop after writing IR or an object respectively. The CLI parser stores `-D` and the rest of compilation does not use it.

If the system call to launch the program fails before reporting a process status, the driver returns 1 with `6:02:04`. LLVM IR verification failure during backend preparation can produce `6:02:01`, including with ACEC disabled.

<a id="neru-plugins"></a>
## Plugins

The [nbindapi header](../include/nbindapi/nbindapi.h) defines the C++20 plugin interface. Build a shared library for the OS and architecture of the compiler process. At load time the library registers handlers that replace calls in source text before parsing. The compiler also expands calls in imported files and tokenizes the generated text again.

<a id="neru-plugin-entry"></a>
### Entry point and plugin descriptor

Include `<nbindapi/nbindapi.h>`. The `NBINDAPI_ENTRY` macro declares the exported function `nbindapi_plugin_v1`. Write the function body after the macro. The following declarations describe ABI version 1.

```cpp
#ifdef _WIN32
#define NBINDAPI_EXPORT __declspec(dllexport)
#else
#define NBINDAPI_EXPORT __attribute__((visibility("default")))
#endif

#define NBINDAPI_ENTRY \
    extern "C" NBINDAPI_EXPORT const ::nbindapi::Plugin* nbindapi_plugin_v1()

namespace nbindapi {
inline constexpr std::uint32_t abi_version = 1;
struct Host;

struct Plugin {
    std::uint32_t abi_version;
    std::uint32_t struct_size;
    bool (*initialize)(const Host* host);
};
}
```

Return the address of a descriptor that lives until the library is unloaded. The loader checks for a non-null descriptor, `abi_version == 1`, `struct_size >= sizeof(nbindapi::Plugin)` and a non-null `initialize` function. It then calls `initialize(&host)`. Loading requires a `true` result and successful registration of every handler. Loading or registration failures produce `6:05:01`.

<a id="neru-plugin-callback"></a>
### Registration and callback signature

The type `nbindapi::Expand` specifies the callback signature. The declarations below omit the function bodies for `Text` and `text`.

```cpp
namespace nbindapi {
struct Text {
    const char* data;
    std::size_t size;
    std::string_view view() const noexcept;
};
constexpr Text text(std::string_view value) noexcept;

enum class Syntax : std::uint32_t { Directive, Keyword };

struct Invocation {
    Syntax syntax;
    Text name;
    Text arguments;
    Text spelling;
    Text path;
    std::uint32_t line;
    std::uint32_t column;
    bool critical;
};

struct Result {
    void* context;
    bool (*replace)(void* context, Text source);
    void (*warning)(void* context, Text message);
    void (*error)(void* context, Text message);
};

using Expand = void (*)(void* user, const Invocation* invocation,
                        const Result* result);

struct Host {
    std::uint32_t abi_version;
    std::uint32_t struct_size;
    void* context;
    bool (*register_expansion)(void* context, Syntax syntax, Text name,
                               Expand callback, void* user);
};
}
```

1. During `initialize` call `host->register_expansion(host->context, syntax, name, callback, user)`. For `Syntax::Directive` the name `answer` matches `@answer(...)` and `@!answer(...)`. For `Syntax::Keyword` it matches an unqualified `answer(...)`. Register the name without parentheses or `@`. A duplicate registration for the same syntax and name returns `false`.
2. The `host` pointer and its context are valid only during `initialize`. The compiler copies the name and retains `callback` and `user`. It calls the handler on the same thread. The plugin manages the lifetime of the data addressed by `user`.
3. During `callback(user, invocation, result)` the `invocation` and `result` pointers and input text are borrowed until the callback returns. `Text.size` counts bytes. Read them through `view()`. A terminating zero is optional for `Text`.
4. For a successful expansion, call `result->replace(result->context, text(source))` once. The compiler copies the text before `replace` returns. An empty replacement removes the call. A second replacement, an embedded zero byte or returning without a replacement causes error `6:05:02`. Pass `result->context` to `warning` and `error` as well.

For `@!answer(f(1))` the fields `name`, `arguments` and `spelling` contain `answer`, `f(1)` and `@!answer(f(1))` respectively. `arguments` preserves whitespace and nested calls as written. The `critical` flag is `true`. The `path` field holds a UTF-8 path. The one-based `line` and `column` locate the start of the call in the current text. Columns count code points.

<a id="neru-plugin-example"></a>
### Example handler for @answer

This plugin replaces `@answer()` with the number 42. Any byte between the parentheses, including a space, causes the handler to report an error.

```cpp
#include <nbindapi/nbindapi.h>

using namespace nbindapi;

void answer(void*, const Invocation* call, const Result* result) {
    if (call->arguments.size != 0) {
        result->error(result->context, text("expected @answer()"));
        return;
    }
    result->replace(result->context, text("42"));
}

bool initialize(const Host* host) {
    return host->register_expansion(host->context, Syntax::Directive,
                                    text("answer"), answer, nullptr);
}

NBINDAPI_ENTRY {
    static const Plugin plugin{abi_version, sizeof(Plugin), initialize};
    return &plugin;
}
```

To try the plugin, save it as `answer.cpp` and the following program as `answer.n`. Its exit status is 42.

```n
dot main() -> sout { return @answer(); };
```

```sh
c++ -std=c++20 -shared -fPIC -Iinclude answer.cpp -o answer.so
build/nlang -p ./answer.so --run answer.n -o answer
```

<a id="neru-plugin-build"></a>
### Building and loading a plugin

The [project example](../examples/nbindapi/plugin.cpp) registers the `twice` handler twice. In [demo.n](../examples/nbindapi/demo.n) the directive `@twice(10)` yields 20 and the call `double_it(11)` yields 22. Build the example from the project root.

```sh
c++ -std=c++20 -shared -fPIC -Iinclude examples/nbindapi/plugin.cpp -o plugin.so
build/nlang -p ./plugin.so --run examples/nbindapi/demo.n -o demo
```

On Windows, use `cl /std:c++20 /LD /Iinclude examples\nbindapi\plugin.cpp /Fe:plugin.dll` from a Developer PowerShell. Pass `-p .\plugin.dll` to nlang. Use `-P DIRECTORY -p NAME` for name lookup or `-P FILE` for a direct load. `-P DIRECTORY` adds a search location and libraries are loaded only when selected. The demo exits with 42. Inspect the status with `$?` in a POSIX shell or `$LASTEXITCODE` in PowerShell.

For `-p NAME` the compiler searches `-P` directories in order and then the working directory. An explicit path in `-p` searches its specified parent directory. Each `-P` must name an existing directory or library file. Other paths produce a load error.

In `@!name(...)`, `!` passes the `critical` flag to a registered callback. An unregistered name is left for the normal compiler. The callback selects diagnostic severity. An error stops expansion, and a callback that warns still supplies replacement source. A missing replacement is an error. Expansion of one source file is limited to 64 passes, 16 MiB of expanded source and 64 MiB of cumulative generated text.

<a id="neru-diagnostics"></a>
## Diagnostics

The printed format is `Severity [stage:section:code]`. A diagnostic with a source span shows the path, line, column and marked source. Errors stop successful compilation, warnings permit output and notes provide context. Terminal colors use white for text, gray for locations, soft yellow for accents, orange for warnings, red for errors and purple for notes. External tools and generated programs can print their own messages independently.

| Stage | Name | Sections |
| --- | --- | --- |
| 1 | Lexer | Comments, numbers, quoted literals, characters |
| 2 | Parser | Expected tokens, declarations and statements, types, ranges, match |
| 3 | Semantics | Declarations, names and assignments, types, lambdas, ranges, match |
| 4 | ForwardCheck | Function limits, memory, workers, analysis limits |
| 5 | Backend | Target, loop control, expression lowering, control flow |
| 6 | Driver | Input, output, modules, arguments, plugins |
| 7 | ACEC | LLVM verification, memory, synchronization |

| ID | Severity | Meaning |
| --- | --- | --- |
| 1:01:03 | Error | Unclosed block comment |
| 1:02:01 | Error | Base-prefixed integer has no digits |
| 1:02:02 | Error | Digit outside the integer base |
| 1:02:03 | Error | Integer literal exceeds 64 bits |
| 1:03:01 | Error | Unknown escape sequence |
| 1:03:02 | Error | Unclosed string or character literal |
| 1:04:01 | Error | Unexpected character |
| 2:01:01 | Error | Expected token missing |
| 2:02:01 | Error | Unexpected closing brace |
| 2:02:02 | Error | Expected a declaration |
| 2:02:03 | Error | Expected a declaration block |
| 2:02:04 | Error | Expected semicolon after expression |
| 2:02:05 | Error | Parser recovery skipped a token, or missing body after else |
| 2:02:06 | Error | Expected an expression |
| 2:03:01 | Error | Expected a type |
| 2:03:02 | Error | Parameter limit is too large |
| 2:04:01 | Error | Invalid range step syntax |
| 2:05:01 | Error | A wildcard match arm must be last |
| 2:05:02 | Error | Match arm has no statement |
| 2:05:03 | Error | Expected a parenthesized match arm |
| 3:01:01 | Error | Name redefined in the same scope |
| 3:02:01 | Warning | Unknown name, treated as implicit auto in experimental code |
| 3:02:02 | Error | Assignment to a constant |
| 3:02:03 | Error | Incompatible assignment types |
| 3:02:04 | Error | Attempt to modify a `.this` expression |
| 3:02:05 | Error | Fixed array length exceeds the supported range |
| 3:03:00 | Warning | Fixed-type bracket syntax may be removed |
| 3:03:01 | Error | Incompatible initializer or function return, or missing return value |
| 3:04:01 | Error | Incompatible lambda returns |
| 3:04:02 | Error | A value-producing lambda can fall through |
| 3:04:03 | Error | Lambda loop control lacks an enclosing lambda-local loop |
| 3:04:04 | Error | Lambda requires a function body |
| 3:04:05 | Error | Lambda expression used as a callee |
| 3:04:06 | Error | Void lambda used where a value is required |
| 3:05:01 | Error | Range bound must be numeric |
| 3:05:02 | Error | Range step must be numeric |
| 3:05:03 | Error | Range step must be positive and finite |
| 3:05:04 | Error | Range bound comparisons disagree on direction |
| 3:06:01 | Error | Match requires a subject value |
| 3:06:02 | Error | Match guard must be scalar |
| 4:01:01 | Error | Function exceeds the 256 argument slot limit |
| 4:02:01 | Error | Null pointer memory access |
| 4:02:02 | Error | Access or reallocation after storage was released |
| 4:02:03 | Error | Free or realloc needs the base of a heap allocation |
| 4:02:04 | Error / warning | Double free through an alias. A known nonnull pointer gives an error. A possibly null pointer gives a warning. |
| 4:02:05 | Error | Access outside known allocation bounds |
| 4:02:06 | Error | Returning an address of stack storage |
| 4:02:07 | Warning | Access may follow release on another path |
| 4:02:08 | Warning | Allocation may already be freed on another path |
| 4:03:01 | Error | Null thread entry point |
| 4:03:02 | Warning | Release while a worker may still access the storage |
| 4:03:03 | Warning | Fork with live workers requires a safe child path |
| 4:03:04 | Warning | Worker may outlive shared stack storage |
| 4:04:01 | Warning | ForwardCheck expression depth budget reached |
| 5:01:01 | Error | LLVM target machine could not be configured |
| 5:02:01 | Error | Break outside a loop |
| 5:02:02 | Error | Continue outside a loop |
| 5:02:03 | Error | Unknown or unsized type in `sizeof` |
| 5:03:01 | Error | Compiler function cannot be lowered |
| 5:03:02 | Warning | Unavailable member lowering |
| 5:03:03 | Warning | Indexing a non-indexable value |
| 5:03:04 | Warning | Partial initializer list lowering |
| 5:03:06 | Error | Bare block expression has no lowering |
| 5:03:07 | Warning | Unknown value during lowering or legacy literal fallback |
| 5:03:08 | Error | Unsupported binary operator |
| 5:03:09 | Warning or error | Unsupported assignment target or invalid increment or decrement |
| 5:03:10 | Error | Unknown assignment target |
| 5:03:11 | Error | Unsupported indirect call |
| 5:03:12 | Warning or error | An unknown function produces a warning and yields 0. An unknown method on a known type produces an error. |
| 5:03:13 | Error | No compatible signature or argument count |
| 5:03:14 | Error | Argument cannot convert to the parameter type |
| 5:03:15 | Error | Value cannot be converted to its destination type |
| 5:04:03 | Error | Lowered range operands must be numeric |
| 5:04:04 | Error | Lowered match guard must be scalar |
| 6:01:01 | Error | Main source could not be opened |
| 6:02:01 | Error | Backend preparation or optimization failed |
| 6:02:02 | Error | Object emission failed |
| 6:02:03 | Error | Linker failed |
| 6:02:04 | Error | Executable could not be started |
| 6:02:05 | Error | Compiler temporary directory could not be created |
| 6:02:06 | Warning | Missing main, falling back to object emission |
| 6:02:07 | Error | LLVM IR emission failed |
| 6:03:01 | Error | Import needs a literal path |
| 6:03:02 | Error | Import file could not be found |
| 6:03:03 | Error | Module source could not be read |
| 6:03:04 | Error | Invalid target decorator |
| 6:03:05 | Error | Invalid export declaration, scope, or namespace name |
| 6:03:06 | Error | Invalid or unknown export entry |
| 6:03:07 | Error | Inaccessible or unknown module member |
| 6:03:08 | Error | Conflicting module binding |
| 6:03:09 | Error | Circular import |
| 6:04:01 | Error | Missing command-line option value or more than 256 template specializations |
| 6:04:02 | Error | Unknown option, duplicate template or wrong type argument count |
| 6:04:03 | Error | Missing input, multiple input files or unknown template |
| 6:04:04 | Error | Run requested for a foreign target |
| 6:04:05 | Error | Invalid color mode |
| 6:04:06 | Error | Invalid optimization level |
| 6:05:01 | Error | Plugin discovery, loading, ABI or registration failed |
| 6:05:02 | Error / warning | Plugin expansion or callback diagnostic |
| 7:01:01 | Error | LLVM verification failed |
| 7:02:01 | Error | Free of non-heap storage |
| 7:02:02 | Warning | Possible double free through an allocation alias |
| 7:02:03 | Error | Returned pointer refers to stack storage |
| 7:02:04 | Error | Null pointer memory access |
| 7:02:05 | Error | Memory access after free |
| 7:02:06 | Error | Known LLVM object bounds exceeded |
| 7:02:07 | Error | Free of interior pointer |
| 7:02:08 | Warning | Memory may have been released on another path |
| 7:02:09 | Error | Definite memory leak |
| 7:02:10 | Warning | Possible memory leak |
| 7:02:11 | Warning | Incomplete leak analysis or ambiguous realloc behavior |
| 7:03:01 | Error | Null thread entry point |
| 7:03:02 | Warning | Under-aligned atomic access |
| 7:03:03 | Warning | Single-thread atomic or fence cannot synchronize worker CPUs |
| 7:03:04 | Warning | Worker access to shared storage without recognized synchronization |
| 7:03:05 | Warning | Process creation from a worker or while holding a mutex |

<a id="neru-faq"></a>
## FAQ

**What is the smallest program?** Write `dot main() -> sout {};`. With no explicit return, this entry point returns zero.

**Where did my executable go?** By default it is beside the source, with `.exe` on Windows. Use `-o` to set a path. If the input has no `main`, the driver emits an object and prints a warning.

**Is return 42 an error when using `--run`?** It is the status returned by the compiled program. When the compiler fails, its diagnostic explains which stage failed.

**Does `0...5` include 5?** Its items are 0 through 4. Use `0...<=5` to include 5. Write `5...>=0(2)` for 5, 3, and 1.

**Can match use a range or arbitrary condition?** Write the condition directly, for example `(s >= 0 && s < 10)`. Put general conditions after specific ones because the first true arm wins.

**Can I call the lambda later?** Store the result with `var v = () { return 42; };`. The body runs when this statement executes.

**Can two names refer to one imported library?** Yes. Each alias selects the public surface of the same canonical module instance. A named export sets the namespace used by a raw import.

**Why can a public function call something I cannot see?** Its body resolves its own module's symbols. The importing file sees that module's export list.

**Where is the standard library?** The executable looks for a sibling `stdlib`, then uses the location recorded in the build. Point `--stdlib-dir` to a directory containing both `n/` and `bsc/` to override it.

**How do I find a substring?** Import `bsc/str` and call `str::index_of(text, needle)`. It returns a byte offset or −1.

**How do I tell end-of-file from a read error?** After `fs::read_line` returns `null`, check `fs::at_end(f)` and `fs::has_error(f)` while the stream is open.

**Why does a module compile on one target but fail on another?** A `$target` declaration can change the module contents by target OS. Check the selected triple and the external libraries it needs.

**What if my code passes `--check` but fails to build?** Backend and ACEC diagnostics occur during lowering or LLVM analysis. Linker errors occur after an object is produced. Use `--emit-llvm` or `-c` to isolate the last stage that succeeds.

**What should I do with a leak warning?** Check whether each success and error path releases or transfers the allocation. A definite leak is an error. The allocation name in the message can help identify which ownership path needs attention.

**Why is `--no-postprocess` different from `-O0`?** `-O0` selects the default LLVM optimization profile and still permits compact linking. `--no-postprocess` skips PostProcess and compact linking for any optimization level.

**Why does a build log lack colors?** Automatic mode expects a terminal. Pass `--color=always` to retain ANSI codes in a pipe. Use `--no-color` for plain logs.

**Can I load a plugin built for a foreign target?** Build the plugin for the compiler host. The N program's target is independent of the plugin's native ABI.

**Where can I see more working programs?** Try [hello](../examples/hello.n), [language examples](../examples/features/), and the [end-to-end fixtures](../tests/e2e/). Names ending in `_wip` cover features with known gaps.
