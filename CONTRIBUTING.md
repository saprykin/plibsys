# Contributing

Below are the basic rules for anyone willing to contribute.

## Reporting issues

Before reporting a bug, check the existing
[issues](https://github.com/saprykin/plibsys/issues) to avoid duplicates.
Include the platform, compiler, CMake version, and a minimal reproducer. When
possible, attach a full failing build or test log.

## Pull requests

- Submit one logical change per pull request.
- Keep the build green: configure with `-DPLIBSYS_TESTS=ON` and run `ctest`.
- New functionality should come with tests in `tests/`.
- Follow the style rules below and run `format-check` before submitting.

## Style rules not enforced by `clang-format`

The job of `.clang-format` is to enforce uniform indentation, spacing, and line
breaks automatically across the code. The following rules are deliberately left
to humans and must be maintained by hand:

- **Include order**. Project headers come first, alphabetically, with the
  module's own header among them; private `*-private.h` headers go after the
  public ones. One blank line separates project headers from system headers.
  `SortIncludes` is disabled in `.clang-format` to preserve this
  platform-specific ordering.

- **Public header structure**. Every public header starts with the
  direct-inclusion guard (`PLIBSYS_H_INSIDE` / `PLIBSYS_COMPILATION` check with
  an `#  error`), so headers are included only through `plibsys.h`, followed by
  the `PLIBSYS_HEADER_<NAME>_H` include guard.

- **Naming**. Functions use the `p_` prefix, types the `P` prefix (`PDir`,
  `PError`), built-in types are `pint`, `pchar`, `pboolean`, and internal
  headers are named `*-private.h`.

- **Multiline macros**. `SkipMacroDefinitionBody` keeps macro bodies untouched;
  format them by hand to ensure better readability.

- **Comments**. `ReflowComments` is off, so `clang-format` never rewraps
  comment lines (they are not covered by `ColumnLimit` either); wrap them
  manually to ensure better readability.

- **License header**. Every new source file starts with the MIT license header
  used throughout the tree. When changing the source of the file, update the
  copyright years in the license header.

- **Type definitions**. Sometimes long `typdef` directives before the list of
  declared functions in a `.h` can lead to long alignments for function return
  types. This can be fixed by comment guards with `/* clang-format off */` and
  `/* clang-format on */` around such specific `typedef`.

- **Other**. In some cases, mostly when static function definitions follow
  static type definitions, `clang-format` can all of them as single block for
  alignment. This can be by-passed by manual alignment of types with comment
  guards as above.

## Automated formatting

Formatting requires `clang-format` 22 or newer; the checked-in `.clang-format`
style uses options introduced in that version. If `clang-format` is not on
`PATH`, set `PLIBSYS_CLANG_FORMAT_EXECUTABLE` to its full path when configuring
with CMake, and reconfigure after installing the tool.

When `clang-format` is available, CMake adds new targets:

- The `format-check` target reports formatting violations without changing
  files and returns a failure status if any are found. Templates, build
  directories, the generated `src/plibsysconfig.h` header, and third-party code
  are excluded.
- The `format` target updates `.c`, `.h`, `.cpp`, and `.hpp` files in the
  `src` and `tests` directories, and in each platform subdirectory. New files
  are included automatically.

The targets can be used as any other CMake target, for example with `make`:

```sh
make format-check
make format
```

Run `format-check` before submitting a pull request.
