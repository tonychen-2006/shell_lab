#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
#include <unistd.h>
#include <string.h>
#include <assert.h>
#include <signal.h>
#include <errno.h>
#include <sys/wait.h> 
#include <ctype.h>

#define MAXLINE 1024
#define MAXJOBS 32

#define RUNNING 1
#define SUSPENDED 2

typedef struct {
    int job_id;
    pid_t pid;
    char cmd[MAXLINE + 1];
    char prefix[MAXLINE + 64];
    int state;
} job_t;

static job_t jobs[MAXJOBS];
static int next_job_id = 1;
static int job_total = 0;

volatile sig_atomic_t fg_pid = 0;

void delete_job(pid_t pid) {
    for (int i = 0; i < job_total; i++) {
        if (jobs[i].pid == pid) {
            for (int j = i; j < job_total - 1; j++) { 
                jobs[j] = jobs[j + 1];
            }
            job_total--;
            return;
        }
    }
}

void safe_append(char *dest, int *len, const char *src) {
    while (*src) {
        dest[*len] = *src;
        (*len)++;
        src++;
    }
    dest[*len] = '\0';
}

void sigint_handler(int sig) {
    if (fg_pid != 0) {
        kill(-fg_pid, SIGINT);
    }
}

void sigquit_handler(int sig) {
    if (fg_pid != 0) {
        kill(-fg_pid, SIGQUIT);
    } else {
        exit(0);
    }
}

void sigchld_handler(int sig) {
    int i;
    int old_errno = errno;
    pid_t pid;
    int status;

    while ((pid = waitpid(-1, &status, WNOHANG | WUNTRACED | WCONTINUED)) > 0) {
        for (i = 0; i < job_total; i++) {
            if (jobs[i].pid == pid) break;
        }
        if (i == job_total) continue;

        char msg[MAXLINE + 128];
        int len = 0;

        if (WIFEXITED(status) || WIFSIGNALED(status)) {
            safe_append(msg, &len, jobs[i].prefix);
            if (WIFEXITED(status)) {
                safe_append(msg, &len, "finished  ");
            } else if (WIFSIGNALED(status)) {
                if (WCOREDUMP(status)) {
                    safe_append(msg, &len, "killed (core dumped)  ");
                } else {
                    safe_append(msg, &len, "killed  ");
                }
            }
            safe_append(msg, &len, jobs[i].cmd);
            safe_append(msg, &len, "\n");
            write(STDOUT_FILENO, msg, len);

            if (pid == fg_pid) fg_pid = 0;
            delete_job(pid);
        } 

        else if (WIFSTOPPED(status)) {
            jobs[i].state = SUSPENDED;
            safe_append(msg, &len, jobs[i].prefix);
            safe_append(msg, &len, "suspended  ");
            safe_append(msg, &len, jobs[i].cmd);
            safe_append(msg, &len, "\n");
            write(STDOUT_FILENO, msg, len);

            if (pid == fg_pid) fg_pid = 0; 
        }

        else if (WIFCONTINUED(status)) {
            jobs[i].state = RUNNING;
            safe_append(msg, &len, jobs[i].prefix);
            safe_append(msg, &len, "continued  ");
            safe_append(msg, &len, jobs[i].cmd);
            safe_append(msg, &len, "\n");
            write(STDOUT_FILENO, msg, len);
        }
    }
    errno = old_errno;
}

void sigtstp_handler(int sig) {
    (void)sig;

    if (fg_pid != 0) {
        kill(-fg_pid, SIGTSTP);
    }
}

void eval(const char **toks, bool bg) { 
    assert(toks);
    if (*toks == NULL) return;
    
    if (strcmp(toks[0], "quit") == 0) {
        if (toks[1] != NULL) {
            const char *msg = "ERROR: quit takes no arguments\n";
            write(STDERR_FILENO, msg, strlen(msg));
        } else {
            exit(0);
        }
        return;
    }

    if (strcmp(toks[0], "jobs") == 0) {
        if (toks[1] != NULL) {
            const char *msg = "ERROR: jobs takes no arguments\n";
            write(STDERR_FILENO, msg, strlen(msg));
        } else {
            sigset_t mask, prev_mask;
            sigemptyset(&mask);
            sigaddset(&mask, SIGCHLD);
            sigprocmask(SIG_BLOCK, &mask, &prev_mask);

            for (int i = 0; i < job_total; i++) {
                char msg[MAXLINE + 64];
                const char *state_str = (jobs[i].state == RUNNING) ? "running" : "suspended";
                snprintf(msg, sizeof(msg), "[%d] (%d)  %s  %s\n", jobs[i].job_id, jobs[i].pid, state_str, jobs[i].cmd);
                write(STDOUT_FILENO, msg, strlen(msg));
            }

            sigprocmask(SIG_SETMASK, &prev_mask, NULL);
        }
        return;
    }

    if (strcmp(toks[0], "nuke") == 0) {
        sigset_t mask, prev_mask;
        sigemptyset(&mask);
        sigaddset(&mask, SIGCHLD);
        sigprocmask(SIG_BLOCK, &mask, &prev_mask);

        if (toks[1] == NULL) {
            for (int i = 0; i < job_total; i++) {
                kill(jobs[i].pid, SIGKILL);
            }
        } else { 
            for (int i = 1; toks[i] != NULL; i++) { 
                bool found = false;

                if (toks[i][0] == '%') {
                    int job_id = atoi(&toks[i][1]);
                    for (int j = 0; j < job_total; j++) {
                        if (jobs[j].job_id == job_id) {
                            kill(jobs[j].pid, SIGKILL);
                            found = true;
                            break;
                        }
                    }

                    if (!found) {
                        char error[64];
                        snprintf(error, sizeof(error), "ERROR: no job %d\n", job_id);
                        write(STDERR_FILENO, error, strlen(error));
                    }
                } else { 
                    pid_t target_pid = atoi(toks[i]);
                    for (int j = 0; j < job_total; j++) {
                        if (jobs[j].pid == target_pid) {
                            kill(jobs[j].pid, SIGKILL);
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        char err[64];
                        snprintf(err, sizeof(err), "ERROR: no PID %d\n", target_pid);
                        write(STDERR_FILENO, err, strlen(err));
                    }
                }
            }
        }

        sigprocmask(SIG_SETMASK, &prev_mask, NULL);
        return;
    }

    if (strcmp(toks[0], "bg") == 0) {
        if (toks[1] == NULL) {
            const char *err = "ERROR: bg needs some arguments\n";
            write(STDERR_FILENO, err, strlen(err));
            return;
        }

        sigset_t mask, prev_mask;
        sigemptyset(&mask);
        sigaddset(&mask, SIGCHLD);
        sigprocmask(SIG_BLOCK, &mask, &prev_mask);

        for (int i = 1; toks[i] != NULL; i++) {
            pid_t target_pid = 0;
            bool is_job_id = false;
            const char *arg = toks[i];
            
            if (arg[0] == '%') {
                is_job_id = true;
                arg++;
            }

            bool valid = true;
            for (int k = 0; arg[k] != '\0'; k++) {
                if (!isdigit(arg[k])) valid = false;
            }

            if (!valid || strlen(arg) == 0) {
                char err[128];
                snprintf(err, sizeof(err), "ERROR: bad argument for bg: %s\n", toks[i]);
                write(STDERR_FILENO, err, strlen(err));
                continue;
            }

            int id = atoi(arg);
            bool found = false;
            int job_index = -1;

            for (int j = 0; j < job_total; j++) {
                if ((is_job_id && jobs[j].job_id == id) || (!is_job_id && jobs[j].pid == id)) {
                    target_pid = jobs[j].pid;
                    job_index = j;
                    found = true;
                    break;
                }
            }

            if (!found) {
                char err[64];
                if (is_job_id) snprintf(err, sizeof(err), "ERROR: no job %d\n", id);
                else snprintf(err, sizeof(err), "ERROR: no PID %d\n", id);
                write(STDERR_FILENO, err, strlen(err));
                continue;
            }

            if (jobs[job_index].state == SUSPENDED) {
                kill(-target_pid, SIGCONT);
            }

            char msg[MAXLINE * 2 + 128];
            snprintf(msg, sizeof(msg), "%srunning  %s\n", jobs[job_index].prefix, jobs[job_index].cmd);
            write(STDOUT_FILENO, msg, strlen(msg));
        }

        sigprocmask(SIG_SETMASK, &prev_mask, NULL);
        return;
    }

    if (strcmp(toks[0], "fg") == 0) {
        if (toks[1] == NULL || toks[2] != NULL) {
            const char *err = "ERROR: fg needs exactly one argument\n";
            write(STDERR_FILENO, err, strlen(err));
            return;
        }

        pid_t target_pid = 0;
        bool is_job_id = false;
        const char *arg = toks[1];
        
        if (arg[0] == '%') {
            is_job_id = true;
            arg++;
        }

        bool valid = true;
        for (int i = 0; arg[i] != '\0'; i++) {
            if (!isdigit(arg[i])) valid = false;
        }

        if (!valid || strlen(arg) == 0) {
            char err[128];
            snprintf(err, sizeof(err), "ERROR: bad argument for fg: %s\n", toks[1]);
            write(STDERR_FILENO, err, strlen(err));
            return;
        }

        int id = atoi(arg);
        bool found = false;
        int job_index = -1;

        sigset_t mask, prev_mask;
        sigemptyset(&mask);
        sigaddset(&mask, SIGCHLD);
        sigprocmask(SIG_BLOCK, &mask, &prev_mask);

        for (int j = 0; j < job_total; j++) {
            if ((is_job_id && jobs[j].job_id == id) || (!is_job_id && jobs[j].pid == id)) {
                target_pid = jobs[j].pid;
                job_index = j;
                found = true;
                break;
            }
        }

        if (!found) {
            char err[64];
            if (is_job_id) snprintf(err, sizeof(err), "ERROR: no job %d\n", id);
            else snprintf(err, sizeof(err), "ERROR: no PID %d\n", id);
            write(STDERR_FILENO, err, strlen(err));
            sigprocmask(SIG_SETMASK, &prev_mask, NULL);
            return;
        }

        if (jobs[job_index].state == SUSPENDED) {
            kill(-target_pid, SIGCONT);
        }

        fg_pid = target_pid;
        sigprocmask(SIG_SETMASK, &prev_mask, NULL);

        while (fg_pid != 0) {
            usleep(1000); 
        }
        return;
    }

    if (job_total >= MAXJOBS) {
        const char *msg = "ERROR: too many jobs\n";
        write(STDERR_FILENO, msg, strlen(msg));
        return;
    }

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGCHLD);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTSTP);
    sigprocmask(SIG_BLOCK, &mask, NULL);

    pid_t pid = fork();

    if (pid < 0) {
        sigprocmask(SIG_UNBLOCK, &mask, NULL);

        char msg[MAXLINE + 32];
        snprintf(msg, sizeof(msg), "ERROR: cannot run %s\n", toks[0]);
        write(STDERR_FILENO, msg, strlen(msg));
        return;
    }

    if (pid == 0) {
        sigprocmask(SIG_UNBLOCK, &mask, NULL);

        setpgid(0, 0);
        close(STDIN_FILENO);
        
        execvp(toks[0], (char * const *)toks);

        char msg[MAXLINE + 32];
        snprintf(msg, sizeof(msg), "ERROR: cannot run %s\n", toks[0]);
        write(STDERR_FILENO, msg, strlen(msg));
        _exit(1);
    }

    if (pid > 0) {
        jobs[job_total].job_id = next_job_id;
        jobs[job_total].pid = pid;
        jobs[job_total].state = RUNNING; 
        strncpy(jobs[job_total].cmd, toks[0], MAXLINE);
        jobs[job_total].cmd[MAXLINE] = '\0';

        snprintf(jobs[job_total].prefix, sizeof(jobs[job_total].prefix), "[%d] (%d)  ", next_job_id, pid);

        if (bg) {
            char msg[MAXLINE * 2 + 128];
            snprintf(msg, sizeof(msg), "%srunning  %s\n", jobs[job_total].prefix, jobs[job_total].cmd);
            write(STDOUT_FILENO, msg, strlen(msg));
        }

        job_total++;
        next_job_id++;

        if (!bg) {
            fg_pid = pid;
            sigprocmask(SIG_UNBLOCK, &mask, NULL);

            while (fg_pid != 0) {
                usleep(1000);
            }
        } else {
            sigprocmask(SIG_UNBLOCK, &mask, NULL);
        }

        return;
    }
}

void parse_and_eval(char *s) {
    assert(s);
    const char *toks[MAXLINE+1];
    
    while (*s != '\0') {
        bool end = false;
        bool bg = false;
        int t = 0;

        while (*s != '\0' && !end) {
            while (*s == '\n' || *s == '\t' || *s == ' ') ++s;
            if (*s != ';' && *s != '&' && *s != '\0') toks[t++] = s;
            while (strchr("&;\n\t ", *s) == NULL) ++s;
            switch (*s) {
            case '&':
                bg = true;
                end = true;
                break;
            case ';':
                end = true;
                break;
            }
            if (*s) *s++ = '\0';
        }
        toks[t] = NULL;
        eval(toks, bg);
    }
}

void prompt() {
    const char *prompt = "crash> ";
    if (write(STDOUT_FILENO, prompt, strlen(prompt))) {}
}

int repl() {
    char *buf = NULL;
    size_t len = 0;
    while (prompt(), getline(&buf, &len, stdin) != -1) {
        parse_and_eval(buf);
    }

    if (buf != NULL) free(buf);
    if (ferror(stdin)) {
        perror("ERROR");
        return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    struct sigaction sa_chld;
    sa_chld.sa_handler = sigchld_handler;
    sigemptyset(&sa_chld.sa_mask);
    sa_chld.sa_flags = SA_RESTART;
    sigaction(SIGCHLD, &sa_chld, NULL);

    struct sigaction sa_int;
    sa_int.sa_handler = sigint_handler;
    sigemptyset(&sa_int.sa_mask);
    sa_int.sa_flags = SA_RESTART;
    sigaction(SIGINT, &sa_int, NULL);

    struct sigaction sa_quit;
    sa_quit.sa_handler = sigquit_handler;
    sigemptyset(&sa_quit.sa_mask);
    sa_quit.sa_flags = SA_RESTART;
    sigaction(SIGQUIT, &sa_quit, NULL);

    struct sigaction sa_tstp;
    sa_tstp.sa_handler = sigtstp_handler;
    sigemptyset(&sa_tstp.sa_mask);
    sa_tstp.sa_flags = SA_RESTART;
    sigaction(SIGTSTP, &sa_tstp, NULL);

    return repl();
}
