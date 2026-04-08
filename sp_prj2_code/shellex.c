/* $begin shellmain */
#include "csapp.h"
#include<errno.h>
#define MAXARGS   128

/* Function prototypes */
void eval(char *cmdline);
int parseline(char *buf, char **argv);
int builtin_command(char **argv); 
int contains_pipe(char *cmdline);
void eval_pipe(char *cmdline);

int main() 
{
    char cmdline[MAXLINE]; /* Command line */

    while (1) {
	/* Read */
	printf("> ");                   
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
    
    strcpy(buf, cmdline);
    bg = parseline(buf, argv); 

    if (argv[0] == NULL)  
	    return;   /* Ignore empty lines */
    
    if (contains_pipe(cmdline)) {
        eval_pipe(cmdline);
        return;
    }
    
    if (!builtin_command(argv)) { //quit -> exit(0), & -> ignore, other -> run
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
    return;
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

void eval_pipe(char *cmdline) {
    char buf[MAXLINE];
    char *pipe_pos;
    int fd[2];
    pid_t pid1, pid2;

    strcpy(buf, cmdline);
    
    pipe_pos = strchr(buf, '|');
    *pipe_pos = '\0';
    char *left = buf;
    char *right = pipe_pos+1;
    
    char *cmd1[MAXARGS];
    char *cmd2[MAXARGS];
    parseline(left, cmd1);
    parseline(right, cmd2);

    if(pipe(fd) < 0) {
        perror("pipe error");
        return;
    }

    if ((pid1 = Fork()) == 0) {
        // child 1 (cmd1)
        dup2(fd[1], STDOUT_FILENO);
        close(fd[0]);
        close(fd[1]);
        if(execvp(cmd1[0], cmd1) < 0) {
            printf("%s : Command not found\n", cmd1[0]);
            exit(0);
        }
    }

    if ((pid2 = Fork()) == 0) {
        // child 2 (cmd2)
        dup2(fd[0], STDIN_FILENO);
        close(fd[0]);
        close(fd[1]);
        if(execvp(cmd2[0], cmd2) < 0) {
            printf("%s : Command not found\n", cmd2[0]);
            exit(0);
        }
    }

    close(fd[0]);
    close(fd[1]);

    waitpid(pid1, NULL, 0);
    waitpid(pid2, NULL, 0);
}
/* $end eval */

/* $begin parseline */
/* parseline - Parse the command line and build the argv array */
int parseline(char *buf, char **argv) 
{
    char *delim;         /* Points to first space delimiter */
    int argc;            /* Number of args */
    int bg;              /* Background job? */

    buf[strlen(buf)-1] = ' ';  /* Replace trailing '\n' with space */
    while (*buf && (*buf == ' ')) /* Ignore leading spaces */
	buf++;

    /* Build the argv list */
    argc = 0;
    while ((delim = strchr(buf, ' '))) {
	argv[argc++] = buf;
	*delim = '\0';
	buf = delim + 1;
	while (*buf && (*buf == ' ')) /* Ignore spaces */
            buf++;
    }
    argv[argc] = NULL;
    
    if (argc == 0)  /* Ignore blank line */
	return 1;

    /* Should the job run in the background? */
    if ((bg = (*argv[argc-1] == '&')) != 0)
	argv[--argc] = NULL;

    return bg;
}
/* $end parseline */


