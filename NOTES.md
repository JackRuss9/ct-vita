# Notes

## The crash of the first attempt

The Vita's kernel refuses a system call made with the stack pointer outside the stack of the thread that makes it, and ends the
program as a stack overflow. Egg of Time runs each of the game's threads on a coroutine whose stack comes from the heap, so the first
system call from one ended the program: the SP in the dumps was always in the coroutine's stack, with plenty left. Dragon Quest IX (v015b)
had the same crash. Here the coroutines' stacks are inside the stack of the game thread (12 MB, `vita/vita.c`, `vita_stack_alloc`).

Measured on a PC: five game threads; the first one uses 318 KB (the movies' decoder), the others under 10.

## Threads

| Thread | Core | |
|---|---|---|
| game | 0 | the game's code, sound mixing, and its share of the drawing |
| side | 1 | the bottom screen's lines |
| strip 2 | 3, or 2 without CapUnlocker | columns of the top screen's lines |
| display | 2 | presentation, input |

## Paced time

On a PC emulated time follows the clock, and the game thread sleeps up to each scanline: 15 thousand waits a second. With `fast_halt`
(`runtime/sched.c`, `rt_paced`) a frame runs as fast as it can and waits once, at its VBlank. Emulated time stands still while a line is drawn, goes on at
half the clock's pace while the game's code runs, and goes to the next event when the game waits. It counts as waiting: a halt, a loop
that comes to the same place with the same registers, and reading the line counter over and over.

`EGG_PACED=1` turns it on in the PC build. Measured there: 60 frames a second at every moment, movie included (56-60 before).

## Versions

- **00.01** First one. Tried on a PC with the same sources: boot, intro movie, title, name, the world map, the first room, save states.

## Next

- See it start on the console, and its first `ct.log`: the time of each part of the drawing.
- The drawing is all in software: 4.1 ms a frame on a PC in the first room. It will be the slow part.
