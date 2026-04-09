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


