/* 
 * echoserveri.c - An iterative echo server 
 */ 
/* $begin echoserverimain */
#include "csapp.h"

// 주식 정보를 담는 이진 트리 노드
typedef struct stock_node {
    int id;                     // 주식 ID
    int cnt;                    // 남은 주식 수량
    int price;                  // 주가
    struct stock_node *left;    // 왼쪽 자식 노드
    struct stock_node *right;   // 오른쪽 자식 노드
} stock_node;

// fd pool 구조체(select() 사용)
typedef struct {
    fd_set connect_set;         // 연결된 fd 집합
    fd_set event_set;           // 이벤트가 발생한 fd 집합
    int maxfd;                  // fd 중 최댓값
    int event_cnt;              // 이벤트가 발생한 fd 개수
    int last_slot;              // fd_list 마지막 인덱스
    int fd_list[FD_SETSIZE];    // 배열에 client fd 값 저장
    rio_t rio_list[FD_SETSIZE]; // rio 입력 버퍼 구조체 배열
} fd_pool;

// 변수 선언
stock_node *stock_root = NULL;  // 이진 트리의 최상단 노드
fd_pool pool;                   // 풀 객체

// 함수 선언
/* 이진 트리 탐색 */
stock_node *insert_node(stock_node *node, int id, int cnt, int price);
stock_node *find_node(stock_node *node, int id);
void print_tree(stock_node *node, char *buf);
void save_tree(stock_node *node, FILE *fp);
void clear_tree(stock_node *node);

/* 파일 I/O */
void load(void);
void save(void);

/* 명령어 처리 */
void show(int connfd);
void buy(int connfd, int id, int amount);
void sell(int connfd, int id, int amount);
void process_cmd(int connfd, char *buf);

/* fd 풀 관리 */
void pool_init(int listenfd);
void pool_add(int connfd);
void pool_check(void);

/* 시그널 핸들러 */
void sig_handler(int sig);




/* 이진 트리 탐색 */
// insert_node : 새 주식 노드 삽입
stock_node *insert_node(stock_node *node, int id, int cnt, int price) {
    if (node == NULL) {                                             // 노드가 비어있을 때,
        stock_node *n = (stock_node *)Malloc(sizeof(stock_node));   // 메모리 새로 할당 후, 데이터 삽입
        n->id = id;
        n->cnt = cnt;
        n->price = price;
        n->left = NULL;
        n->right = NULL;
        return n;
    }
    if (id < node->id) node->left = insert_node(node->left, id, cnt, price);        // 작으면, 왼쪽 노드
    else if (id > node->id) node->right = insert_node(node->right, id, cnt, price); // 크면, 오른쪽 노드
    return node;                                                                    // 같으면 스킵
}

// find_node : id를 사용하여 노드 탐색
stock_node *find_node(stock_node *node, int id) {
    if (node == NULL)   return NULL;                        // 없으면, null
    if (id == node->id) return node;                        // 있으면, 노드 주소값
    if (id <  node->id) return find_node(node->left,  id);  // 찾는 값이 작으면, 왼쪽 노드
    return find_node(node->right, id);                      // 찾는 값이 크면, 오른쪽 노드
}

// print_tree : 중위순회로 주식 리스트 출력 (id 개수 가격)
void print_tree(stock_node *node, char *buf) {
    if (node == NULL) return;
    print_tree(node->left, buf);
    char tmp[64];
    sprintf(tmp, "%d %d %d\n", node->id, node->cnt, node->price);
    strcat(buf, tmp);
    print_tree(node->right, buf);
}

// save_tree : 주식 리스트 stock.txt file에 저장
void save_tree(stock_node *node, FILE *fp) {
    if (node == NULL) return;
    save_tree(node->left, fp);
    fprintf(fp, "%d %d %d\n", node->id, node->cnt, node->price);
    save_tree(node->right, fp);
}

// clear_tree : 후위순회로 트리 메모리 해제
void clear_tree(stock_node *node) {
    if (node == NULL) return;
    clear_tree(node->left);
    clear_tree(node->right);
    free(node);
}

/* 파일 I/O */
// load : stock.txt 파일 로드
void load(void) {
    FILE *fp = fopen("stock.txt", "r");
    if (fp == NULL) {
        fprintf(stderr, "Error: cannot open stock.txt\n");
        exit(1);
    }
    int id, cnt, price;
    while (fscanf(fp, "%d %d %d", &id, &cnt, &price) == 3)
        stock_root = insert_node(stock_root, id, cnt, price);
    fclose(fp);
}

// save : stock.txt 파일 저장
void save(void) {
    FILE *fp = fopen("stock.txt", "w");
    if (fp == NULL) {
        fprintf(stderr, "Error: cannot open stock.txt for write\n");
        return;
    }
    save_tree(stock_root, fp);
    fclose(fp);
}

/* 명령어 처리 */
// show : 클라이언트에게 현재 주식 리스트 전송
void show(int connfd) {
    char buf[MAXLINE];
    memset(buf, 0, MAXLINE);            // buf 배열 0으로 초기화
    print_tree(stock_root, buf);        // 트리 노드 값들로 배열 채우기
    Rio_writen(connfd, buf, MAXLINE);   // 전송하기
}

// buy : 주식 id를 amount만큼 구매
void buy(int connfd, int id, int amount) {
    char buf[MAXLINE];
    memset(buf, 0, MAXLINE);

    stock_node *node = find_node(stock_root, id);   // 주식 찾기
    if (node == NULL || node->cnt < amount) {       // 없으면, 예외 처리
        strcpy(buf, "Not enough left stock\n");
    } else {                                        // 있으면, amount만큼 주식 구매
        node->cnt -= amount;
        strcpy(buf, "[buy] success\n");
    }
    Rio_writen(connfd, buf, MAXLINE);               // 전송하기
}

// sell : 주식 id를 amount만큼 판매
void sell(int connfd, int id, int amount) {
    char buf[MAXLINE];
    memset(buf, 0, MAXLINE);

    stock_node *node = find_node(stock_root, id);   // 주식 찾기
    if (node != NULL)                               // 있으면, amount만큼 주식 판매
        node->cnt += amount;

    strcpy(buf, "[sell] success\n");
    Rio_writen(connfd, buf, MAXLINE);               // 전송하기
}

// process_cmd : 전체 명령어 문자열 파싱 후, 명령어 호출
void process_cmd(int connfd, char *buf) {
    char cmd[16];
    int  id, amount;

    if (strncmp(buf, "show", 4) == 0) {                                 // 앞 4글자로 판별하기
        show(connfd);
    } else if (sscanf(buf, "%15s %d %d", cmd, &id, &amount) == 3) {     // buy, sell은 뒤에 인자가 있어서, sscanf 사용
        if      (strcmp(cmd, "buy")  == 0) buy(connfd,  id, amount);
        else if (strcmp(cmd, "sell") == 0) sell(connfd, id, amount);
    }
}

/* fd 풀 관리 */
// pool_init : pool 초기화
void pool_init(int listenfd) {
    pool.maxfd = listenfd;                  // maxfd를 listenfd로 설정
    pool.last_slot = -1;                    // 마지막 인덱스 번호 -1로 설정
    FD_ZERO(&pool.connect_set);             // connect_set(연결된 fd 집합)을 전부 0으로 설정
    FD_SET(listenfd, &pool.connect_set);    // listenfd만 1로 설정
    for (int i = 0; i < FD_SETSIZE; i++)
        pool.fd_list[i] = -1;               // -1 : 비어있다는 의미
}

// pool_add : pool 새 클라이언트 fd를 추가
void pool_add(int connfd) {
    pool.event_cnt--;                                       // listenfd의 연결 요청 처리 -> event_cnt 1 감소
    for (int i = 0; i < FD_SETSIZE; i++) {                  // fd_list 순회
        if (pool.fd_list[i] < 0) {                          // 빈 슬롯 찾으면,
            pool.fd_list[i] = connfd;                       // connfd 저장
            Rio_readinitb(&pool.rio_list[i], connfd);       // Rio_readinitb -> 소켓이랑 연동하기
            FD_SET(connfd, &pool.connect_set);              // client의 connect_set를 1로 설정
            if (connfd > pool.maxfd) pool.maxfd = connfd;   // maxfd 갱신
            if (i > pool.last_slot) pool.last_slot = i;     // last_slot 갱신
            return;
        }
    }
    app_error("pool_add: no available slot");
}

// pool_check : event_set에 기존 클라이언트 fd를 처리
void pool_check(void) {
    char buf[MAXLINE];
    for (int i = 0; i <= pool.last_slot && pool.event_cnt > 0; i++) {   // last_slot까지 & event_cnt 0 될 때까지 반복
        int fd = pool.fd_list[i];                                       // 현재 슬롯의 fd
        if (fd < 0 || !FD_ISSET(fd, &pool.event_set)) continue;         // fd가 빈 값이거나, 비트가 꺼져있다면, 스킵
        
        pool.event_cnt--;                                               // event_cnt 1 감소

        int n = Rio_readlineb(&pool.rio_list[i], buf, MAXLINE);         // Rio_readlineb으로 client의 소켓 buf에서 한 줄 읽기
        if (n > 0 && strncmp(buf, "exit", 4) != 0) {                    // exit 명령어 -> 종료
            printf("server received %d bytes\n", n);
            process_cmd(fd, buf);                                       // process_cmd 실행
        } else {
            Close(fd);                                                  // fd 닫기
            FD_CLR(fd, &pool.connect_set);                              // connect_set에서 비트 0으로 설정
            pool.fd_list[i] = -1;                                       // -1 -> 빈칸으로 설정
        }
    }
}

/* 시그널 핸들러 */
// sig_handler : ctrl+c -> 종료하기
void sig_handler(int sig) {
    save();
    clear_tree(stock_root);
    exit(0);
}

/* main 함수 */
int main(int argc, char **argv) {
    // 포트 번호 입력 확인
    if (argc != 2) {
        fprintf(stderr, "usage: %s <port>\n", argv[0]);
        exit(0);
    }
    // signal 등록
    Signal(SIGINT, sig_handler);

    // stock.txt 로드하기
    load();

    // listenfd 선언
    int listenfd = Open_listenfd(argv[1]);
    pool_init(listenfd);

    while (1) {
        // event_set을 connect_set으로 초기화
        pool.event_set = pool.connect_set;
        // 프로세스 대기
        pool.event_cnt = Select(pool.maxfd + 1, &pool.event_set, NULL, NULL, NULL);

        // 새로운 client 연결 -> accept
        if (FD_ISSET(listenfd, &pool.event_set)) {
            struct sockaddr_storage caddr;
            socklen_t clen = sizeof(caddr);

            // connfd 선언
            int connfd = Accept(listenfd, (SA *)&caddr, &clen);
            pool_add(connfd);
        }

        // 기존 client -> 기존 클라이언트 fd 처리
        pool_check();
    }

    return 0;
}