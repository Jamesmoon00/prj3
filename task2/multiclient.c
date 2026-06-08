#include "csapp.h"
#include <sys/time.h>

#define MAX_CLIENT  100
#define ORDER_PER_CLIENT 20   // 클라이언트당 요청 수
#define STOCK_NUM   5         // stock.txt 종목 수 (ID 1~5)
#define BUY_SELL_MAX 5        // 1회 최대 거래량

int main(int argc, char **argv)
{
    pid_t pids[MAX_CLIENT];
    int runprocess = 0, status, i;
    int clientfd, num_client, workload;
    char *host, *port, buf[MAXLINE];
    rio_t rio;

    if (argc < 4 || argc > 5) {
        fprintf(stderr, "usage: %s <host> <port> <client#> [workload]\n", argv[0]);
        fprintf(stderr, "  workload: 0=mixed(default), 1=show_only, 2=write_only\n");
        exit(0);
    }

    host       = argv[1];
    port       = argv[2];
    num_client = atoi(argv[3]);
    workload   = (argc == 5) ? atoi(argv[4]) : 0;

    struct timeval start, end;
    gettimeofday(&start, NULL);  // 시작 시간 측정

    /* 클라이언트 프로세스 fork */
    while (runprocess < num_client) {
        pids[runprocess] = fork();
        if (pids[runprocess] < 0) return -1;

        if (pids[runprocess] == 0) {  /* 자식 프로세스 */
            clientfd = Open_clientfd(host, port);
            Rio_readinitb(&rio, clientfd);
            srand((unsigned int)getpid());

            for (i = 0; i < ORDER_PER_CLIENT; i++) {
                int option;
                if      (workload == 1) option = 0;                // show only
                else if (workload == 2) option = 1 + rand() % 2;   // buy or sell only
                else                   option = rand() % 3;         // mixed

                if (option == 0) {  // show
                    strcpy(buf, "show\n");
                } else if (option == 1) {  // buy
                    sprintf(buf, "buy %d %d\n",
                            rand() % STOCK_NUM + 1,
                            rand() % BUY_SELL_MAX + 1);
                } else {  // sell
                    sprintf(buf, "sell %d %d\n",
                            rand() % STOCK_NUM + 1,
                            rand() % BUY_SELL_MAX + 1);
                }

                Rio_writen(clientfd, buf, strlen(buf));
                Rio_readnb(&rio, buf, MAXLINE);  // 응답 수신 (출력 생략)
            }

            Close(clientfd);
            exit(0);
        }
        runprocess++;
    }

    /* 모든 자식 종료 대기 */
    for (i = 0; i < num_client; i++)
        waitpid(pids[i], &status, 0);

    gettimeofday(&end, NULL);  // 종료 시간 측정
    double elapsed = (end.tv_sec - start.tv_sec)
                   + (end.tv_usec - start.tv_usec) / 1000000.0;

    const char *wl_name[] = {"mixed", "show_only", "write_only"};
    printf("Elapsed: %.4f sec | clients: %d | workload: %s\n",
           elapsed, num_client, wl_name[workload]);

    return 0;
}
