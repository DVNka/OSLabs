#include <unistd.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <pthread.h>

int str_len(const char *s){
    int n = 0;
    while (s[n] != '\0'){
        n++;
    }
    return n;
}

void out_str(const char *s){
    write(1, s, (size_t)str_len(s));
}

void err_str(const char *s){
    write(2, s, (size_t)str_len(s));
}

void out_ulong(unsigned long v){
    char buf[24];
    int pos = 24;
    if (v == 0){
        pos--;
        buf[pos] = '0';
    }
    while (v > 0){
        pos--;
        buf[pos] = (char)('0' + v % 10);
        v /= 10;
    }
    write(1, buf + pos, (size_t)(24 - pos));
}

int parse_long(const char *s, long *out){
    long r = 0;
    int i = 0;
    if (s[0] == '\0'){
        return -1;
    }
    while (s[i] != '\0'){
        if (s[i] < '0' || s[i] > '9'){
            return -1;
        }
        r = r * 10 + (s[i] - '0');
        i++;
    }
    *out = r;
    return 0;
}

double *alloc_doubles(long count){
    void *p = mmap(NULL, (size_t)count * sizeof(double), PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (p == MAP_FAILED){
        return NULL;
    }
    return (double *)p;
}

void free_doubles(double *m, long count){
    munmap((void *)m, (size_t)count * sizeof(double));
}

long long now_us(void){
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long long)tv.tv_sec * 1000000LL + (long long)tv.tv_usec;
}

typedef struct {
    long rows;
    long cols;
    long win;
    long k;
    double *kernel;
    double *a;
    double *b;
} Task;

long clamp_index(long i, long size){
    if (i < 0){
        return 0;
    }
    if (i >= size){
        return size - 1;
    }
    return i;
}

unsigned long long rng_state = 88172645463325252ULL;

unsigned long long rng_next(void){
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

double rng_double(void){
    return (double)(rng_next() % 2000001ULL) / 1000000.0 - 1.0;
}

void fill_random(double *m, long count){
    for (long i = 0; i < count; i++){
        m[i] = rng_double();
    }
}

void fill_kernel(double *kernel, long win){
    long total = win * win;
    for (long i = 0; i < total; i++){
        kernel[i] = 1.0 / (double)total;
    }
}

double convolve_cell(const Task *t, const double *src, long r, long c){
    long half = t->win / 2;
    double sum = 0.0;
    for (long dr = -half; dr <= half; dr++){
        for (long dc = -half; dc <= half; dc++){
            long rr = clamp_index(r + dr, t->rows);
            long cc = clamp_index(c + dc, t->cols);
            sum += src[rr * t->cols + cc] * t->kernel[(dr + half) * t->win + (dc + half)];
        }
    }
    return sum;
}

void convolve_rows(const Task *t, const double *src, double *dst, long row_from, long row_to){
    for (long r = row_from; r < row_to; r++){
        for (long c = 0; c < t->cols; c++){
            dst[r * t->cols + c] = convolve_cell(t, src, r, c);
        }
    }
}

double *run_sequential(Task *t){
    double *src = t->a;
    double *dst = t->b;
    for (long pass = 0; pass < t->k; pass++){
        convolve_rows(t, src, dst, 0, t->rows);
        double *tmp = src;
        src = dst;
        dst = tmp;
    }
    return src;
}

typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    long count;
    long waiting;
    long generation;
} Barrier;

void barrier_init(Barrier *b, long count){
    pthread_mutex_init(&b->mutex, NULL);
    pthread_cond_init(&b->cond, NULL);
    b->count = count;
    b->waiting = 0;
    b->generation = 0;
}

void barrier_destroy(Barrier *b){
    pthread_mutex_destroy(&b->mutex);
    pthread_cond_destroy(&b->cond);
}

void barrier_wait(Barrier *b){
    pthread_mutex_lock(&b->mutex);
    long gen = b->generation;
    b->waiting++;
    if (b->waiting == b->count){
        b->generation++;
        b->waiting = 0;
        pthread_cond_broadcast(&b->cond);
    } else {
        while (gen == b->generation){
            pthread_cond_wait(&b->cond, &b->mutex);
        }
    }
    pthread_mutex_unlock(&b->mutex);
}

typedef struct {
    Task *task;
    Barrier *barrier;
    long row_from;
    long row_to;
} ThreadArg;

void *worker(void *p){
    ThreadArg *arg = (ThreadArg *)p;
    Task *t = arg->task;
    double *src = t->a;
    double *dst = t->b;
    for (long pass = 0; pass < t->k; pass++){
        convolve_rows(t, src, dst, arg->row_from, arg->row_to);
        barrier_wait(arg->barrier);
        double *tmp = src;
        src = dst;
        dst = tmp;
    }
    return NULL;
}

pthread_t *alloc_threads(long count){
    void *p = mmap(NULL, (size_t)count * sizeof(pthread_t), PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (p == MAP_FAILED){
        return NULL;
    }
    return (pthread_t *)p;
}

void free_threads(pthread_t *m, long count){
    munmap((void *)m, (size_t)count * sizeof(pthread_t));
}

ThreadArg *alloc_args(long count){
    void *p = mmap(NULL, (size_t)count * sizeof(ThreadArg), PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (p == MAP_FAILED){
        return NULL;
    }
    return (ThreadArg *)p;
}

void free_args(ThreadArg *m, long count){
    munmap((void *)m, (size_t)count * sizeof(ThreadArg));
}

double *run_parrelel(Task *t, long threads){
    pthread_t *ids = alloc_threads(threads);
    ThreadArg *args = alloc_args(threads);
    if (ids == NULL || args == NULL){
        err_str("mmap_failed\n");
        _exit(1);
    }
    Barrier barrier;
    barrier_init(&barrier, threads);

    long base = t->rows / threads;
    long extra = t->rows % threads;
    long row = 0;
    for (long i = 0; i < threads; i++){
        long size = base;
        if (i < extra){
            size++;
        }
        args[i].task = t;
        args[i].barrier = &barrier;
        args[i].row_from = row;
        args[i].row_to = row + size;
        row += size;
        if (pthread_create(&ids[i], NULL, worker, &args[i]) != 0){
            err_str("pthread_create failed\n");
            _exit(1);
        }
    }
    for (long i = 0; i < threads; i++){
        pthread_join(ids[i], NULL);
    }
    barrier_destroy(&barrier);
    free_threads(ids, threads);
    free_args(args, threads);
    if (t->k % 2 == 0){
        return t->a;
    }
    return t->b;
}

int str_eq(const char *a, const char *b){
    int i = 0;
    while (a[i] != '\0' && a[i] == b[i]){
        i++;
    }
    return a[i] == b[i];
}

typedef struct {
    long rows;
    long cols;
    long win;
    long k;
    long threads;
    int pause;
} Config;

int parse_args(int argc, char **argv, Config *cfg){
    cfg->rows = 1000;
    cfg->cols = 1000;
    cfg->win = 3;
    cfg->k = 10;
    cfg->threads = 4;
    cfg->pause = 0;
    int i = 1;
    while (i < argc){
        if (str_eq(argv[i], "-p")){
            cfg->pause = 1;
            i++;
            continue;
        }
        if (i + 1 >= argc){
            return -1;
        }
        long v = 0;
        if (parse_long(argv[i + 1], &v) != 0 || v <= 0){
            return -1;
        }
        if (str_eq(argv[i], "-r")){
            cfg->rows = v;
        } else if (str_eq(argv[i], "-c")){
            cfg->cols = v;
        } else if (str_eq(argv[i], "-w")){
            cfg->win = v;
        } else if (str_eq(argv[i], "-k")){
            cfg->k = v;
        } else if (str_eq(argv[i], "-t")){
            cfg->threads = v;
        } else {
            return -1;
        }
        i += 2;
    }
    if (cfg->win % 2 == 0){
        return -1;
    }
    return 0;
}

void copy_doubles(double *dst, const double *src, long count){
    for (long i = 0; i < count; i++){
        dst[i] = src[i];
    }
}

long count_diff(const double *x, const double *y, long count){
    long diff = 0;
    for (long i = 0; i < count; i++){
        if (x[i] != y[i]){
            diff++;
        }
    }
    return diff;
}

void out_fixed3(long long milli){
    long long whole = milli / 1000;
    long long frac = milli % 1000;
    out_ulong((unsigned long)whole);
    out_str(".");
    if (frac < 100){
        out_str("0");
    }
    if (frac < 10){
        out_str("0");
    }
    out_ulong((unsigned long)frac);
}

int main(int argc, char **argv){
    Config cfg;
    if (parse_args(argc, argv, &cfg) != 0){
        err_str("usage: ./lab2 [-r rows] [-c cols] [-w win] [-k passes] [-t threads] [-p]\n");
        err_str("all numbers must be positive, win must be odd\n");
        return 1;
    }
    long count = cfg.rows * cfg.cols;
    long kcount = cfg.win * cfg.win;
    double *a = alloc_doubles(count);
    double *b = alloc_doubles(count);
    double *a2 = alloc_doubles(count);
    double *b2 = alloc_doubles(count);
    double *kernel = alloc_doubles(kcount);
    if (a == NULL || b == NULL || a2 == NULL || b2 == NULL || kernel == NULL){
        err_str("mmap failed");
        return 1;
    }

    fill_kernel(kernel, cfg.win);
    fill_random(a, count);
    copy_doubles(a, a2, count);
    Task seq;
    seq.rows = cfg.rows;
    seq.cols = cfg.cols;
    seq.k = cfg.k;
    seq.win = cfg.win;
    seq.kernel = kernel;
    seq.a = a;
    seq.b = b;

    Task par = seq;
    par.a = a2;
    par.b = b2;
    
    out_str("pid: ");
    out_ulong((unsigned long)getpid());
    out_str("\n");

    long long s0 = now_us();
    double *res_seq = run_sequential(&seq);
    long long s1 = now_us();
    long long t1 = s1 - s0;

    if (cfg.pause){
        out_str("press Enter to start parallel run\n");
        char ch;
        read(0, &ch, 1);
    }

    long long p0 = now_us();
    double *res_par = run_parrelel(&par, cfg.threads);
    long long p1 = now_us();
    long long tp = p1 - p0;

    double speedup = (double)t1 / (double)(tp > 0 ? tp : 1);
    double efficiency = speedup / (double)cfg.threads;

    out_str("matrix: ");
    out_ulong((unsigned long)cfg.rows);
    out_str(" x ");
    out_ulong((unsigned long)cfg.cols);
    out_str(", window: ");
    out_ulong((unsigned long)cfg.win);
    out_str(", passes: ");
    out_ulong((unsigned long)cfg.k);
    out_str("\nsequential, ms: ");
    out_fixed3(t1);
    out_str("\nthreads | time, ms | speedup | efficiency\n");
    out_ulong((unsigned long)cfg.threads);
    out_str(" | ");
    out_fixed3(tp);
    out_str(" | ");
    out_fixed3((long long)(speedup * 1000.0 + 0.5));
    out_str(" | ");
    out_fixed3((long long)(efficiency * 1000.0 + 0.5));
    out_str("\n");

    long diff = count_diff(res_seq, res_par, count);
    if (diff == 0){
        out_str("results match\n");
    } else {
        out_str("results DIFFER, mismatched cells: ");
        out_ulong((unsigned long)diff);
        out_str("\n");
    }

    free_doubles(a, count);
    free_doubles(b, count);
    free_doubles(a2, count);
    free_doubles(b2, count);
    free_doubles(kernel, kcount);

    return diff == 0 ? 0 : 2;
}