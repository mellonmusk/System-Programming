/* $begin shellmain */
#include "csapp.h"
#include <errno.h>
#include <unistd.h>
#define MAXARGS   128
#define MAXJOBS 128
#define MAXPIDS_PER_JOB 64

/* Job states */
#define UNDEF 0   /* undefined / empty slot */
#define FG    1   /* running in foreground */
#define BG    2   /* running in background */
#define ST    3   /* stopped (via SIGTSTP) */

typedef struct {
    int jid;
    pid_t pgid; // process group id (= pid of first child in pipeline)
    int state;
    char cmdline[MAXLINE];
    pid_t pids[MAXPIDS_PER_JOB]; // all child pids in this job (needed to track pipe jobs)
    int num_pids; // total children in this job
    int done_pids; // how many have already terminated
} job_t;

/* Shared globals */
job_t jobs[MAXJOBS]; // job list
int nextjid = 1; // next jid to assign
volatile pid_t fg_pgid = 0; // pgid of current foreground job
pid_t shell_pgid;          // shell 자신의 process group id (terminal control 반환용)

/* Function prototypes */
void eval(char *cmdline);
int parseline(char *buf, char **argv);
int tokenize(char *buf, char **argv);
int builtin_command(char **argv); 
int contains_pipe(char *cmdline);
void eval_pipe(char *cmdline, int bg);

/* Job list operations */
void init_jobs(void);
int add_job(pid_t pgid, int state, const char *cmdline, pid_t *pids, int num_pids);
int delete_job(pid_t pgid);
job_t *find_job_pgid(pid_t pgid);
job_t *find_job_pid(pid_t pid);
job_t *find_job_jid(int jid);
pid_t parse_job_arg(char *arg);
void list_jobs(void);

/* FG wait helper */
void waitfg(pid_t pgid, sigset_t *prev_mask);
 
/* Signal handlers */
void sigchld_handler(int sig);
void sigint_handler(int sig);
void sigtstp_handler(int sig);

job_t *find_most_recent_job(int allowed_states);

int main() 
{
    char cmdline[MAXLINE]; /* Command line */

    init_jobs(); 

    Signal(SIGCHLD, sigchld_handler);
    Signal(SIGINT, sigint_handler);
    Signal(SIGTSTP, sigtstp_handler);

    // Ignore SIGTTOU so that tcsetpgrp() calls inside builtins (fg)
    // don't inadvertently suspend the shell itself.
    Signal(SIGTTOU, SIG_IGN);
    shell_pgid = tcgetpgrp(STDIN_FILENO);   // shell의 원래 터미널 group 저장

    while (1) {
	/* Read */
        printf("CSE4100-SP-P2> ");   
        fflush(stdout);

        if (fgets(cmdline, MAXLINE, stdin) == NULL) {
            if (feof(stdin)) {
                exit(0);  // Ctrl+D
            } else {
                perror("fgets error");
                continue;
            }
        }
        /* Evaluate */
        eval(cmdline);
    } 
}
/* $end shellmain */
  
/* $begin eval */
/* eval - Evaluate a command line */
void eval(char *cmdline) 
{
    char *argv[MAXARGS]; /* Argument list execve() */
    char buf[MAXLINE];   /* Holds modified command line */
    int bg;              /* Should the job run in bg or fg? */
    pid_t pid;           /* Process id */
    sigset_t mask, prev;

    strcpy(buf, cmdline);
    bg = parseline(buf, argv); 

    if (argv[0] == NULL)  
	    return;   /* Ignore empty lines */
    
    if (contains_pipe(cmdline)) {
        eval_pipe(cmdline, bg);
        return;
    }
    
    if (builtin_command(argv)) return;
     
    // In parent process, block SIGCHLD before fork so the handler cannot 
    // run between Fork() and add_job(), which would leave a zombie untracked.
    sigemptyset(&mask);
    sigaddset(&mask, SIGCHLD);
    sigprocmask(SIG_BLOCK, &mask, &prev);

    if((pid = Fork()) == 0) { // child
        sigprocmask(SIG_SETMASK, &prev, NULL); // restore signals
        setpgid(0, 0); // own process group
        if (execvp(argv[0], argv) < 0) {	//ex) /bin/ls ls -al &
            printf("%s: Command not found.\n", argv[0]);
            exit(0);
        }
    }
    // Parent calls setpgid() here because if parent was scheduled prior to child,
    // child might receive SIGINT before calling setpgid() inside the child
    setpgid(pid, pid);
    /* Parent waits for foreground job to terminate */
    if (!bg) {
        pid_t pids[1] = { pid };
        add_job(pid, FG, cmdline, pids, 1);
        fg_pgid = pid;
        tcsetpgrp(STDIN_FILENO, pid);   // 터미널 제어권 child에게 넘김
        waitfg(pid, &prev); // waitfg unblocks SIGCHLD
    } 
    else {
        pid_t pids[1] = { pid };
        add_job(pid, BG, cmdline, pids, 1);
        sigprocmask(SIG_SETMASK, &prev, NULL);
        job_t *j = find_job_pgid(pid);
        printf("[%d] %d %s", j ? j->jid : 0, (int)pid, cmdline);
        fflush(stdout);
    }
}

// sleep until the foreground job (pgid) finishes or stops
// called with SIGCHLD blocked
void waitfg(pid_t pgid, sigset_t *prev_mask)
{
    while (fg_pgid == pgid)
        sigsuspend(prev_mask);            /* atomically unblock & sleep */
    sigprocmask(SIG_SETMASK, prev_mask, NULL);
    tcsetpgrp(STDIN_FILENO, shell_pgid);   // 터미널 제어권 child에게 넘김
}

/* If first arg is a builtin command, run it and return true */
int builtin_command(char **argv) 
{
    if (!strcmp(argv[0], "quit")) /* quit command */
	exit(0);  

    if (!strcmp(argv[0], "exit")) /* exit command */
	exit(0);

    if (!strcmp(argv[0], "cd")) { /* cd command */
        if(argv[1] == NULL) {
            fprintf(stderr, "cd: missing argument\n");
        } else if (chdir(argv[1]) < 0) {
                perror("cd error");
        }
        return 1;
    }
    
    if (!strcmp(argv[0], "&"))    /* Ignore singleton & */
    	return 1;

    /* jobs command */
    if (!strcmp(argv[0], "jobs")) {
        list_jobs();
        return 1;
    }

    /* fg <job> command */
    if (!strcmp(argv[0], "fg")) {
        pid_t pgid;
        if (argv[1] == NULL) {
            /* 인자 없으면 가장 최근 Stopped 또는 BG job 선택 */
            job_t *j = find_most_recent_job(ST | BG);
            if (!j) {
                fprintf(stderr, "fg: no current job\n");
                return 1;
            }
            pgid = j->pgid;
        } 
        else {
            pgid = parse_job_arg(argv[1]); // skip %
            if (pgid < 0) {
                fprintf(stderr, "fg: no such job\n");
                return 1;
            }
        }
        job_t *j = find_job_pgid(pgid);
        if (!j) {
            fprintf(stderr, "fg: no such job\n");
            return 1;
        }

        // Block SIGCHLD before updating state and fg_pgid to avoid
        // a race where the job finishes before waitfg() sleeps.
        sigset_t mask, prev;
        sigemptyset(&mask);
        sigaddset(&mask, SIGCHLD);
        sigprocmask(SIG_BLOCK, &mask, &prev);

        j->state = FG;
        fg_pgid  = pgid;
        // Send SIGCONT in case the job was stopped
        kill(-pgid, SIGCONT);
        tcsetpgrp(STDIN_FILENO, pgid);   // 터미널 제어권 child에게 넘김
        waitfg(pgid, &prev); // blocks until job exits or stops 
        return 1;
    }

    /* bg <job> command */
    if (!strcmp(argv[0], "bg")) {
        pid_t pgid;
        if (argv[1] == NULL) {
            /* 인자 없으면 가장 최근 Stopped job만 선택 */
            job_t *j = find_most_recent_job(ST);
            if (!j) {
                fprintf(stderr, "bg: no current job\n");
                return 1;
            }
            pgid = j->pgid;
        } else {
            pgid = parse_job_arg(argv[1]);
            if (pgid < 0) {
                fprintf(stderr, "bg: no such job\n");
                return 1;
            }
        }
        job_t *j = find_job_pgid(pgid);
        if (!j) {
            fprintf(stderr, "bg: no such job\n");
            return 1;
        }

        j->state = BG;
        kill(-pgid, SIGCONT);
        printf("[%d] %d %s", j->jid, (int)pgid, j->cmdline);
        fflush(stdout);
        return 1;
    }

    /* kill <job> command */
    if (!strcmp(argv[0], "kill")) {
        if (argv[1] == NULL) {
            fprintf(stderr, "kill: argument required (%%jid or pid)\n");
            return 1;
        }
        pid_t pgid = parse_job_arg(argv[1]);
        if (pgid < 0) {
            fprintf(stderr, "kill: no such job\n");
            return 1;
        }
        /* Send SIGTERM to the entire process group */
        // wake up stopped job so that it can receive SIGTERM
        job_t *j = find_job_pgid(pgid);
        if (!j) {
            fprintf(stderr, "kill: no such job\n");
            return 1;
        }
        if (j->state == ST) {
            kill(-pgid, SIGCONT);
        }
        if (kill(-pgid, SIGTERM) < 0)
            perror("kill");
        return 1;
    }
    
    return 0;                     /* Not a builtin command */
}

/* pipe */
int contains_pipe(char *cmdline){
    return (strchr(cmdline, '|') != NULL);
}

void eval_pipe(char *cmdline, int bg)
{
    char *cmds[MAXARGS];   // list of commands
    int num_cmds = 0;

    char buf[MAXLINE];
    strncpy(buf, cmdline, MAXLINE - 1);
    buf[MAXLINE - 1] = '\0';

    // Split by '|'
    char *token = strtok(buf, "|");
    while (token != NULL) {
        cmds[num_cmds++] = token;
        token = strtok(NULL, "|");
    }

    int i;
    int in_fd = -1; 
    int fd[2];
    pid_t pid;
    pid_t first_pgid  = 0;
    pid_t child_pids[MAXPIDS_PER_JOB];
    int num_children = 0;
    sigset_t mask, prev;

    // Block SIGCHLD before any fork
    sigemptyset(&mask);
    sigaddset(&mask, SIGCHLD);
    sigprocmask(SIG_BLOCK, &mask, &prev);

    for (i = 0; i < num_cmds; i++) {
        char *argv[MAXARGS];

        // Parse each command
        parseline(cmds[i], argv);

        if (argv[0] == NULL) continue;

        // Create pipe (except last command)
        if (i < num_cmds - 1) {
            if (pipe(fd) < 0) {
                perror("pipe error");
                if (in_fd >= 0) close(in_fd);
                if (first_pgid > 0) kill(-first_pgid, SIGKILL); 
                sigprocmask(SIG_SETMASK, &prev, NULL);
                return;
            }
        }

        // Fork process
        if ((pid = Fork()) == 0) {
            // child
            sigprocmask(SIG_SETMASK, &prev, NULL);

            /* Put first child in its own group; others join that group */
            if (i == 0)
                setpgid(0, 0);
            else
                setpgid(0, first_pgid);

            // input from previous pipe
            if (in_fd >= 0) {
                dup2(in_fd, STDIN_FILENO);
                close(in_fd);
            }

            // output to next pipe
            if (i < num_cmds - 1) {
                dup2(fd[1], STDOUT_FILENO);
                close(fd[0]);
                close(fd[1]);
            }

            if (execvp(argv[0], argv) < 0) {
                printf("%s: Command not found.\n", argv[0]);
                exit(1);
            }
        }

        // Parent process
        if (i == 0) {
            first_pgid = pid;
            setpgid(pid, pid);          /* race-avoidance mirror */
        } 
        else {
            setpgid(pid, first_pgid);
        }

        /* Track this child */
        if (num_children < MAXPIDS_PER_JOB)
            child_pids[num_children++] = pid;

        if (in_fd >= 0)
            close(in_fd);

        if (i < num_cmds - 1) {
            close(fd[1]);      // parent doesn't write
            in_fd = fd[0];     // next command reads from here
        }
        else {
            in_fd = -1;
        }
    }

    if (num_children == 0) {
        sigprocmask(SIG_SETMASK, &prev, NULL);
        return;
    }

    if (!bg) {
        add_job(first_pgid, FG, cmdline, child_pids, num_children);
        fg_pgid = first_pgid;
        tcsetpgrp(STDIN_FILENO, first_pgid);   // 터미널 제어권 child에게 넘김
        waitfg(first_pgid, &prev);
    } 
    else {
        add_job(first_pgid, BG, cmdline, child_pids, num_children);
        sigprocmask(SIG_SETMASK, &prev, NULL);
        job_t *j = find_job_pgid(first_pgid);
        printf("[%d] %d %s", j ? j->jid : 0, (int)first_pgid, cmdline);
        fflush(stdout);
    }
    return;
}
/* $end eval */

/* $begin parseline */
int tokenize(char *buf, char **argv) {
    int argc = 0;
    char *p = buf;

    // Replace trailing newline with space (if present)
    size_t len = strlen(buf);
    if (len > 0 && buf[len-1] == '\n')
        buf[len-1] = ' ';

    while (*p) {
        while(*p && isspace(*p)) 
            p++;
        if(*p == '\0') break;

        if(*p == '|') {
            argv[argc++] = "|";
            p++;
            continue;
        } 
        
        if (*p == '&') {
            argv[argc++] = "&";
            p++;
            continue;
        }
        
        if(*p == '"' || *p == '\'') {
            char quote = *p;
            p++; // skip opening quote
            argv[argc++] = p;
            while(*p && *p != quote) p++;
            if (*p) {
                *p = '\0';
                p++;
            }
            continue;
        }

        argv[argc++] = p;
        while (*p && !isspace(*p) && *p != '|' && *p != '&') {
            p++;
        }

        /* Terminate the token */
        char delim = *p;
        *p = '\0';

        /* If we stopped on an operator, add it as a separate token (using literal) */
        if (delim == '|' || delim == '&') {
            argv[argc++] = (delim == '&' ? "&" : "|");
            p++;                        /* Move past the operator */
        } else if (isspace(delim)) {
            p++;                        /* Skip the space we just nulled */
        }
    }
    argv[argc] = NULL;
    return argc;
}
/* parseline - Parse the command line and build the argv array */
int parseline(char *buf, char **argv) 
{
    int argc;            /* Number of args */
    int bg;              /* Background job? */
    
    argc = tokenize(buf, argv);

    if (argc == 0)  /* Ignore blank line */
	    return 1;

    /* Should the job run in the background? */
    if ((bg = (*argv[argc-1] == '&')) != 0)
	    argv[--argc] = NULL;

    // for (int k = 0; argv[k] != NULL; k++) {
    //     printf("argv[%d] = [%s]\n", k, argv[k]);
    // }

    return bg;
}
/* $end parseline */


/* Job list management */
void init_jobs (void) {
    memset(jobs, 0, sizeof(jobs));
}

// insert a new job into the list.
// Returns the assigned jid, or 0 on failure.
int add_job(pid_t pgid, int state, const char *cmdline,
            pid_t *pids, int num_pids)
{
    for (int i = 0; i < MAXJOBS; i++) {
        if (jobs[i].state == UNDEF) {
            jobs[i].pgid      = pgid;
            jobs[i].state     = state;
            jobs[i].jid       = nextjid++;
            jobs[i].done_pids = 0;
            jobs[i].num_pids  = (num_pids < MAXPIDS_PER_JOB)
                                 ? num_pids : MAXPIDS_PER_JOB;
            for (int k = 0; k < jobs[i].num_pids; k++)
                jobs[i].pids[k] = pids[k];
            strncpy(jobs[i].cmdline, cmdline, MAXLINE - 1);
            jobs[i].cmdline[MAXLINE - 1] = '\0';
            return jobs[i].jid;
        }
    }
    fprintf(stderr, "add_job: job list full\n");
    return 0;
}

// remove job identified by pgid
int delete_job(pid_t pgid)
{
    for (int i = 0; i < MAXJOBS; i++) {
        if (jobs[i].state != UNDEF && jobs[i].pgid == pgid) {
            memset(&jobs[i], 0, sizeof(job_t));
            return 1;
        }
    }
    return 0;
}

// look up job by process group id
job_t *find_job_pgid(pid_t pgid)
{
    for (int i = 0; i < MAXJOBS; i++)
        if (jobs[i].state != UNDEF && jobs[i].pgid == pgid)
            return &jobs[i];
    return NULL;
}

// look up job by any of its child pids
// essential for pipeline jobs where pid ≠ pgid for most children
job_t *find_job_pid(pid_t pid)
{
    for (int i = 0; i < MAXJOBS; i++) {
        if (jobs[i].state == UNDEF) continue;
        for (int k = 0; k < jobs[i].num_pids; k++)
            if (jobs[i].pids[k] == pid)
                return &jobs[i];
    }
    return NULL;
}

// look up job by job-id
job_t *find_job_jid(int jid)
{
    for (int i = 0; i < MAXJOBS; i++)
        if (jobs[i].state != UNDEF && jobs[i].jid == jid)
            return &jobs[i];
    return NULL;
}

/*
 * parse_job_arg
 *
 * Parses the argument to fg/bg/kill:
 *   %N  → look up jid N, return its pgid
 *   N   → treat as pgid directly (or search by pgid)
 * Returns pgid on success, -1 if not found.
 */
pid_t parse_job_arg(char *arg)
{
    if (arg == NULL) return -1;

    if (arg[0] == '%') {
        int jid = atoi(arg + 1);
        if (jid <= 0) return -1;
        job_t *j = find_job_jid(jid);
        return j ? j->pgid : -1;
    } else {
        pid_t pgid = (pid_t)atoi(arg);
        if (pgid <= 0) return -1;
        job_t *j = find_job_pgid(pgid);
        // If the pgid isn't found in our list, return it anyway so
        // kill() can still send a signal (the job may have just finished).
        return j ? j->pgid : pgid;
    }
}

/* 가장 최근 job (jid가 가장 큰 job)을 찾는다 */
job_t *find_most_recent_job(int allowed_states)
{
    job_t *most_recent = NULL;
    for (int i = 0; i < MAXJOBS; i++) {
        if (jobs[i].state == UNDEF) continue;
        if ((jobs[i].state & allowed_states) != 0) {
            if (most_recent == NULL || jobs[i].jid > most_recent->jid)
                most_recent = &jobs[i];
        }
    }
    return most_recent;
}

// print all non-FG jobs (BG and ST)
void list_jobs(void)
{
    for (int i = 0; i < MAXJOBS; i++) {
        if (jobs[i].state == UNDEF || jobs[i].state == FG) continue;
        const char *s = (jobs[i].state == BG) ? "Running" : "Stopped";
        printf("[%d] %d %s\t\t%s",
               jobs[i].jid, (int)jobs[i].pgid, s, jobs[i].cmdline);
    }
    fflush(stdout);
}


/* Signal handlers */
// reaps all terminated or stopped zombie children and update job status
void sigchld_handler (int sig) {
    int saved_errno = errno;
    pid_t pid;
    int status;

    while ((pid = waitpid(-1, &status, WNOHANG | WUNTRACED)) > 0) {
        job_t *j = find_job_pid(pid); // search job by individual pid

        if (j == NULL) {
            // in case of unexpected child
            errno = saved_errno;
            continue;
        }

        /* stopped by signal (e.g. Ctrl + Z) */
        if (WIFSTOPPED(status)) {
            if (j->state != ST) {
                j->state = ST;
                if (fg_pgid == j->pgid) 
                    fg_pgid = 0; // wake up for waitfg()
                printf("\n[%d]+ Stopped\t\t%s", j->jid, j->cmdline);
                fflush(stdout);
            }
            errno = saved_errno;
            continue;
        }

        /* terminated child */
        j->done_pids++;

        // finalize the job when ALL its children have exited
        // remove from job list, print message if needed, update shell status
        if (j->done_pids == j->num_pids) {
            if (j->state == BG || j->state == ST) {   // BG or previously stopped
                if (WIFSIGNALED(status)) {
                    printf("\n[%d]+ Terminated\t\t%s", j->jid, j->cmdline);
                } else {
                    printf("\n[%d]+ Done\t\t%s", j->jid, j->cmdline);
                }
                fflush(stdout);
            }

            if (fg_pgid == j->pgid)
                fg_pgid = 0;

            delete_job(j->pgid);
        }
        errno = saved_errno;
    }
}

// Ctrl + C
// Shell receives signal and forwards SIGINT to the foreground process group only
void sigint_handler (int sig) {
    if (fg_pgid > 0) { // forground job exists
        kill(-fg_pgid, SIGINT); // entire pipeline
        ssize_t n = write(STDOUT_FILENO, "\n", 1);
        (void)n;
    }
}

// Ctrl + Z
// Forward SIGTSTP to the foreground process group only.
void sigtstp_handler (int sig) {
    if (fg_pgid > 0){
        kill(-fg_pgid, SIGTSTP);
        ssize_t n = write(STDOUT_FILENO, "\n", 1);
        (void)n;
    }
}