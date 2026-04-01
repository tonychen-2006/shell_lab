# `crash`: A Minimal C Shell

## Overview
`crash` is a custom, minimal command-line shell written in C. It supports basic execution of foreground and background processes, job control, and signal handling. This project demonstrates core operating system concepts such as process creation (`fork`/`exec`), signal handling, process groups, and basic string parsing.

## Features
* **Foreground & Background Execution:** Run commands normally or append `&` to run them in the background.
* **Job Control:** * `jobs`: Lists all current background and suspended jobs.
  * `fg [%job_id | pid]`: Brings a background or suspended job to the foreground.
  * `bg [%job_id | pid]`: Resumes a suspended job in the background.
* **Process Management:** * `nuke [%job_id | pid]`: Force kills a specific job or all jobs if no argument is provided.
  * `quit`: Exits the shell safely.
* **Robust Signal Handling:**
  * `SIGINT` (Ctrl+C): Forwards the interrupt to the foreground process.
  * `SIGQUIT` (Ctrl+\): Quits the shell if no foreground process is running, otherwise kills the foreground process.
  * `SIGTSTP` (Ctrl+Z): Suspends the current foreground process.
  * `SIGCHLD`: Asynchronously reaps zombie processes and reports state changes (finished, killed, suspended, continued).

## Usage

### Compilation
Ensure you have a C compiler installed (like `gcc`).
```bash
gcc -Wall -Werror -o crash crash.c
