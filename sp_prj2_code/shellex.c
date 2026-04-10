/* $begin shellmain */
#include "csapp.h"
#include <errno.h>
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
int nextjid; // next jid to assign
volatile pid_t fg_pgid = 0; // pgid of current foreground job

/* Function prototypes */
void eval(char *cmdline);
int parseline(char *buf, char **argv);
int tokenize(char *buf, char **argv);
int builtin_command(char **argv); 
int contains_pipe(char *cmdline);
void eval_pipe(char *cmdline);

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

    while (1) {
	/* Read */
        printf("> ");   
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
        eval_pipe(cmdline);
        return;
    }
    
    if (builtin_command(argv)) return;
     
    if((pid = Fork()) == 0) { // child
        if (execvp(argv[0], argv) < 0) {	//ex) /bin/ls ls -al &
            printf("%s: Command not found.\n", argv[0]);
            exit(0);
        }
    }

    /* Parent waits for foreground job to terminate */
    if (!bg){ 
        int status;
        Waitpid(pid, &status, 0);
    }
    else//when there is background process!
        printf("%d %s", pid, cmdline);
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
        } else {
            if (chdir(argv[1]) < 0) {
                perror("cd error");
            }
        }
        return 1;
    }
    
    if (!strcmp(argv[0], "&"))    /* Ignore singleton & */
    	return 1;
    return 0;                     /* Not a builtin command */
}

/* pipe */
int contains_pipe(char *cmdline){
    return (strchr(cmdline, '|') != NULL);
}

void eval_pipe(char *cmdline)
{
    char *cmds[MAXARGS];   // list of commands
    int num_cmds = 0;

    char buf[MAXLINE];
    strcpy(buf, cmdline);

    // Split by '|'
    char *token = strtok(buf, "|");
    while (token != NULL) {
        cmds[num_cmds++] = token;
        token = strtok(NULL, "|");
    }

    int i;
    int in_fd = 0; // initially stdin
    int fd[2];
    pid_t pid;

    for (i = 0; i < num_cmds; i++) {
        char *argv[MAXARGS];

        // Parse each command
        parseline(cmds[i], argv);

        // Create pipe (except last command)
        if (i < num_cmds - 1) {
            if (pipe(fd) < 0) {
                perror("pipe error");
                return;
            }
        }

        // Fork process
        if ((pid = Fork()) == 0) {
            // child

            // input from previous pipe
            if (in_fd != 0) {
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
                exit(0);
            }
        }

        // Parent process
        if (in_fd != 0)
            close(in_fd);

        if (i < num_cmds - 1) {
            close(fd[1]);      // parent doesn't write
            in_fd = fd[0];     // next command reads from here
        }
    }

    // Wait for all children
    for (i = 0; i < num_cmds; i++) {
        wait(NULL);
    }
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
    // char *delim;         /* Points to first space delimiter */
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


/* Signal handlers */
// reaps all terminated or stopped zombie children and update job status
void sigchld_handler (int sig) {
    int saved_errno = errno;
    pid_t pid;
    int status;

    while ((pid = waitpid(-1, &status, WNOHANG | WUNTRACED)) > 0) {
        job_t *j = find_job_pid(pid); // search job by individual pid

        if(j == NULL) {
            // in case of unexpected child
            errno = saved_errno;
            continue;
        }

        /* stopped by signal (e.g. Ctrl + Z) */
        if (WIFSTOPPED(status)) {
            if(j->state != ST) {
                j->state = ST;
                if(fg_pgid == j->pgid) 
                    fg_pgid = 0; // wake up for waitfg()
                printf("\n[%d]+ Stopped\t\t%s", j->jid, j->cmdline);
                fflush(stdout);
            }
            errno = saved_errno;
            continue;
        }

        /* terminated (normally or by signal) */
        j -> done_pids++;
        if(WIFSIGNALED(status)) {
            // print terminated when ALL the processes in a job is terminated
            if (j->done_pids == j->num_pids) {
                if (j->state != FG) { // fg termination is silent
                    printf("\n[%d]+ Terminated\t\t%s", j->jid, j->cmdline);
                    fflush(stdout);
                }
            }
        }
        // finalize the job when ALL its children have exited
        // remove from job list, print message if needed, update shell status
        if (j->done_pids == j->num_pids) {
            if (j->state == BG) {
                printf("\n[%d]+ Done\t\t%s", j->jid, j->cmdline);
                fflush(stdout);
            }
            if (fg_pgid == j->pgid)
                fg_pgid = 0;
            delete_job(j->pgid);
        }

    }
    errno = saved_errno;
}

// Ctrl + C
// Shell receives signal and forwards SIGINT to the foreground process group only
void sigint_handler (int sig) {
    if (fg_pgid > 0) // forground job exists
        kill(-fg_pgid, SIGINT); // entire pipeline
}

// Ctrl + Z
// Forward SIGTSTP to the foreground process group only.
void sigtstp_handler (int sig) {
    if (fg_pgid > 0)
        kill(-fg_pgid, SIGTSTP);
}