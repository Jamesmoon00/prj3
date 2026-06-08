/*
 * echoserveri.c - An iterative echo server
 */
/* $begin echoserverimain */
#include "csapp.h"

// worker thread 개수 (normal testing 4 이하로)
#define NTHREADS  4
// bounded buffer 크기
#define SBUFSIZE  16

// 주식 정보를 담는 이진 트리 노드
typedef struct stock_node {
    int id;                     // 주식 ID
    int cnt;                    // 남은 주식 수량
    int price;                  // 주가
    int readcnt;                // 현재 읽고 있는 스레드 수
    sem_t mutex;                // readcnt 보호
    sem_t w;                    // buy/sell 함수 보호
    struct stock_node *left;      // 왼쪽 자식 노드
    struct stock_node *right;     // 오른쪽 자식 노드
} stock_node;

// buf_t : worker thread가 처리할 fd들의 bounded buffer
typedef struct {
    int *data;      // fd 저장 배열
    int size;       // 버퍼 크기
    int front;      // 꺼낼 위치
    int rear;       // 넣을 위치
    sem_t mutex;    // 버퍼 접근 보호
    sem_t slots;    // 빈 슬롯 수 카운팅 세마포어
    sem_t items;    // 채운 슬롯 수 카운팅 세마포어
} buf_t;

// 변수 선언
stock_node *stock_root = NULL;    // 이진 트리의 최상단 노드
buf_t wbuf;                     // bounded buffer 객체

// 함수 선언
/* Readers-Writers */
void read_lock(stock_node *n);
void read_unlock(stock_node *n);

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

/* Bounded buffer */
void buf_init(buf_t *b, int n);
void buf_push(buf_t *b, int fd);
int  buf_pop(buf_t *b);

/* 스레드 */
void  handle_conn(int fd);
void *worker_fn(void *arg);

/* 시그널 핸들러 */
void sig_handler(int sig);




/* Readers-Writers */
// read_lock : 읽기 잠금 획득
void read_lock(stock_node *n) {
    P(&n->mutex);
    if (++n->readcnt == 1) P(&n->w);    // 첫번째 reader가 w를 잠가 writer 블록
    V(&n->mutex);
}

// read_unlock : 읽기 잠금 해제
void read_unlock(stock_node *n) {
    P(&n->mutex);
    if (--n->readcnt == 0) V(&n->w);    // 마지막 reader가 w를 해제해 writer 허용
    V(&n->mutex);
}


/* 이진 트리 탐색 */
// insert_node : 새 주식 노드 삽입
stock_node *insert_node(stock_node *node, int id, int cnt, int price) {
    if (node == NULL) {                                                   // 노드가 비어있을 때,
        stock_node *n = (stock_node *)Malloc(sizeof(stock_node));         // 메모리 새로 할당 후, 데이터 삽입
        n->id = id;
        n->cnt = cnt;
        n->price = price;
        n->readcnt = 0;
        Sem_init(&n->mutex, 0, 1);  // 세마포어 초기화
        Sem_init(&n->w, 0, 1);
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
    if (node == NULL) return NULL;                          // 없으면, null
    if (id == node->id) return node;                        // 있으면, 노드 주소값
    if (id < node->id) return find_node(node->left,  id);   // 찾는 값이 작으면, 왼쪽 노드
    return find_node(node->right, id);                      // 찾는 값이 크면, 오른쪽 노드
}

// print_tree : 중위순회로 주식 리스트 출력 (id 개수 가격)
void print_tree(stock_node *node, char *buf) {
    if (node == NULL) return;
    print_tree(node->left, buf);
    read_lock(node);
    char tmp[64];
    sprintf(tmp, "%d %d %d\n", node->id, node->cnt, node->price);
    read_unlock(node);  // 각 노드를 read_lock으로 보호한다.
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

// clear_tree : 후위순회로 트리 메모리
void clear_tree(stock_node *node) {
    if (node == NULL) return;
    clear_tree(node->left);
    clear_tree(node->right);
    sem_destroy(&node->mutex);  // 세마포어 해제
    sem_destroy(&node->w);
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
    print_tree(stock_root, buf);        // 트리 노드 값들로 배열 채우기 (노드별 read_lock 내부 적용)
    Rio_writen(connfd, buf, MAXLINE);   // 전송하기
}

// buy : 주식 id를 amount만큼 구매
void buy(int connfd, int id, int amount) {
    char buf[MAXLINE];
    memset(buf, 0, MAXLINE);

    stock_node *node = find_node(stock_root, id);   // 주식 찾기
    if (node == NULL) {
        strcpy(buf, "Not enough left stocks\n");
    } else {
        P(&node->w);                              // writer lock
        if (node->cnt >= amount) {                // 있으면, amount만큼 주식 구매
            node->cnt -= amount;
            strcpy(buf, "[buy] success\n");
        } else {                                  // 없으면, 예외 처리
            strcpy(buf, "Not enough left stocks\n");
        }
        V(&node->w);                              // writer lock 해제
    }
    Rio_writen(connfd, buf, MAXLINE);             // 전송하기
}

// sell : 주식 id를 amount만큼 판매
void sell(int connfd, int id, int amount) {
    char buf[MAXLINE];
    memset(buf, 0, MAXLINE);

    stock_node *node = find_node(stock_root, id);   // 주식 찾기
    if (node != NULL) {
        P(&node->w);                              // writer lock
        node->cnt += amount;                      // 있으면, amount만큼 주식 판매
        V(&node->w);                              // writer lock 해제
    }
    strcpy(buf, "[sell] success\n");
    Rio_writen(connfd, buf, MAXLINE);             // 전송하기
}

// process_cmd : 전체 명령어 문자열 파싱 후, 명령어 호출
void process_cmd(int connfd, char *buf) {
    char cmd[16];
    int  id, amount;

    if (strncmp(buf, "show", 4) == 0) {                                 // 앞 4글자로 판별하기
        show(connfd);
    } else if (sscanf(buf, "%15s %d %d", cmd, &id, &amount) == 3) {    // buy, sell은 뒤에 인자가 있어서, sscanf 사용
        if      (strcmp(cmd, "buy")  == 0) buy(connfd,  id, amount);
        else if (strcmp(cmd, "sell") == 0) sell(connfd, id, amount);
    }
}


/* Bounded buffer */
// buf_init : bounded buffer 초기화
void buf_init(buf_t *b, int n) {
    b->data  = Calloc(n, sizeof(int));
    b->size  = n;
    b->front = b->rear = 0;
    Sem_init(&b->mutex, 0, 1);  // 버퍼 접근 보호
    Sem_init(&b->slots, 0, n);  // 빈 슬롯 n개
    Sem_init(&b->items, 0, 0);  // 채운 슬롯 0개
}

// buf_push : master thread(producer) -> 빈 슬롯이 생길 때까지 대기 후 삽입
void buf_push(buf_t *b, int fd) {
    P(&b->slots);                               // 빈 슬롯 대기
    P(&b->mutex);
    b->data[(++b->rear) % b->size] = fd;        // fd 삽입
    V(&b->mutex);
    V(&b->items);                               // 아이템 수 증가
}

// buf_pop : worker thread(consumer) -> 아이템이 생길 때까지 대기 후 삭제
int buf_pop(buf_t *b) {
    int fd;
    P(&b->items);                               // 아이템 대기
    P(&b->mutex);
    fd = b->data[(++b->front) % b->size];       // fd 삭제
    V(&b->mutex);
    V(&b->slots);                               // 빈 슬롯 수 증가
    return fd;
}


/* 스레드 함수 */
// handle_conn : 클라이언트 fd에서 줄 단위로 읽어 명령어를 처리
void handle_conn(int fd) {
    char buf[MAXLINE];
    rio_t rio;
    int n;
    Rio_readinitb(&rio, fd);
    while ((n = Rio_readlineb(&rio, buf, MAXLINE)) > 0) { // client가 종료해서 Rio_readlineb가 0을 반환할 때까지 반복
        if (strncmp(buf, "exit", 4) == 0) break;          // exit 명령 시 연결 종료
        process_cmd(fd, buf);
    }
}

// worker_fn : worker thread 함수
void *worker_fn(void *arg) {
    Pthread_detach(pthread_self());     // Pthread_detach : 종료 시 자원 자동 해제
    while (1) {
        int fd = buf_pop(&wbuf);        // bounded buffer에서 fd 꺼내기
        handle_conn(fd);                // 클라이언트 처리
        Close(fd);                      // fd 닫기
    }
    return NULL;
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

    // bounded buffer 초기화
    buf_init(&wbuf, SBUFSIZE);

    // worker thread 풀 생성
    pthread_t tid;
    for (int i = 0; i < NTHREADS; i++)
        Pthread_create(&tid, NULL, worker_fn, NULL);

    // listenfd 선언
    int listenfd = Open_listenfd(argv[1]);

    // master thread: 연결 수락 후 bounded buffer에 삽입
    while (1) {
        struct sockaddr_storage caddr;
        socklen_t clen = sizeof(caddr);
        int connfd = Accept(listenfd, (SA *)&caddr, &clen);  // 새 연결 수락
        buf_push(&wbuf, connfd);                             // worker에게 fd 전달
    }

    return 0;
}
/* $end echoserverimain */
