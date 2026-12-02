#define PQ_CAT2(a,b) a##b
#define PQ_CAT(a,b) PQ_CAT2(a,b)
#define PQCHQC_NAMESPACE(s) PQ_CAT(PREFIX, s)
