# Contributing

- `src/plan.cpp` decides how to spend the bytes. It knows nothing of Windows, and `tests/tests.cpp` tests it
- `src/squeeze.cpp` reads and writes the videos with Media Foundation
- `src/main.cpp` is the window, drawn with Direct2D. `clipvise --picture out.png work` draws it into a file. The kinds are empty, work, done, dark, long and tr

Every text is there in English and Turkish, side by side. Please run `tests\real.ps1` when you change how videos are written.
