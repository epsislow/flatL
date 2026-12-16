
#include "flat_locale.h"
#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_number.h"
#include "flat_json_binary.h"

#include <ctype.h>
#include <math.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JQ_MAX_TOKENS 512
#define JQ_MAX_NODES 256
#define JQ_MAX_SEGS 32
#define JQ_TEXT_MAX 256

typedef enum { JT_EOF, JT_DOLLAR, JT_DOT, JT_LB, JT_RB, JT_LP, JT_RP, JT_COMMA,
               JT_STAR, JT_AT, JT_OP, JT_STR, JT_NUM, JT_ID } JqTokKind;
typedef struct { JqTokKind k; char s[JQ_TEXT_MAX]; double n; int pos; } JqTok;
typedef struct { JqTok t[JQ_MAX_TOKENS]; int n, i; const char *src; } JqLex;
typedef enum { JS_KEY, JS_INDEX, JS_STAR, JS_LISTMARK, JS_AT } JqSegKind;
typedef struct { JqSegKind k; char key[JQ_TEXT_MAX]; int ix; } JqSeg;
typedef struct { JqSeg s[JQ_MAX_SEGS]; int n; } JqPath;
typedef enum { JN_AND, JN_OR, JN_NOT, JN_EXISTS, JN_CMP, JN_BETWEEN, JN_IS,
               JN_LEN, JN_IN, JN_HAS, JN_CONTAINS, JN_STARTS, JN_ENDS, JN_TYPE } JqNodeKind;
typedef struct {
    JqNodeKind k; int a,b; JqPath path; char op[3]; char word[16];
    double x,y; FlatValue vals[32]; int val_n; int flag; int negate;
} JqNode;
typedef struct { JqNode n[JQ_MAX_NODES]; int count, root; } JqAst;
typedef struct { int idx[JQ_MAX_SEGS]; int n; } JqContext;

static int jq_reserve(void **items, size_t *capacity, size_t need, size_t item_size) {
    size_t next; void *grown;
    if (need <= *capacity) return 0;
    if (!item_size || need > SIZE_MAX / item_size) return -1;
    next = *capacity ? *capacity : 4;
    while (next < need) {
        if (next > SIZE_MAX / 2) { next = need; break; }
        next *= 2;
    }
    if (next > SIZE_MAX / item_size) return -1;
    grown = realloc(*items, next * item_size);
    if (!grown) return -1;
    *items = grown; *capacity = next; return 0;
}

static void jq_copy_text(char *dst,size_t cap,const char *src) {
    size_t n=strlen(src); if(n>=cap)n=cap-1; memcpy(dst,src,n); dst[n]='\0';
}
static int jq_addtok(JqLex *l, JqTokKind k, const char *s, size_t n, int pos) {
    JqTok *t;
    if (l->n >= JQ_MAX_TOKENS || n >= JQ_TEXT_MAX) return -1;
    t=&l->t[l->n++]; memset(t,0,sizeof(*t)); t->k=k; t->pos=pos;
    if (s && n) { memcpy(t->s,s,n); t->s[n]='\0'; }
    return 0;
}
static int jq_lex(const char *s, JqLex *l) {
    int i=0; memset(l,0,sizeof(*l)); l->src=s;
    while (s[i]) {
        int st=i; char c=s[i];
        if (isspace((unsigned char)c)) { i++; continue; }
        if (c=='$') { if(jq_addtok(l,JT_DOLLAR,NULL,0,i++)) return -1; continue; }
        if (c=='.') { if(jq_addtok(l,JT_DOT,NULL,0,i++)) return -1; continue; }
        if (c=='[') { if(jq_addtok(l,JT_LB,NULL,0,i++)) return -1; continue; }
        if (c==']') { if(jq_addtok(l,JT_RB,NULL,0,i++)) return -1; continue; }
        if (c=='(') { if(jq_addtok(l,JT_LP,NULL,0,i++)) return -1; continue; }
        if (c==')') { if(jq_addtok(l,JT_RP,NULL,0,i++)) return -1; continue; }
        if (c==',') { if(jq_addtok(l,JT_COMMA,NULL,0,i++)) return -1; continue; }
        if (c=='*') { if(jq_addtok(l,JT_STAR,NULL,0,i++)) return -1; continue; }
        if (c=='@') { if(jq_addtok(l,JT_AT,NULL,0,i++)) return -1; continue; }
        if (c=='='||c=='!'||c=='<'||c=='>') {
            i++; if ((c=='!'||c=='<'||c=='>') && s[i]=='=') i++;
            if(c=='!' && s[i-1]!='=') return -1;
            if(jq_addtok(l,JT_OP,s+st,(size_t)(i-st),st)) return -1;
            continue;
        }
        if(c=='"') {
            char b[JQ_TEXT_MAX]; int z=0; i++;
            while(s[i] && s[i]!='"') {
                char v=s[i++];
                if(v=='\\') { v=s[i++]; if(!v) return -1;
                    if(v=='n') v='\n'; else if(v=='r') v='\r'; else if(v=='t') v='\t';
                }
                if(z+1>=JQ_TEXT_MAX) return -1;
                b[z++]=v;
            }
            if(s[i]!='"') return -1;
            i++;
            if(jq_addtok(l,JT_STR,b,(size_t)z,st)) return -1;
            continue;
        }
        if(c=='-' || isdigit((unsigned char)c)) {
            char *e; double v=flat_strtod(s+i,&e);
            if(e==s+i || !isfinite(v)) return -1;
            i=(int)(e-s); if(jq_addtok(l,JT_NUM,s+st,(size_t)(i-st),st)) return -1;
            l->t[l->n-1].n=v; continue;
        }
        if(isalpha((unsigned char)c)||c=='_') {
            i++; while(isalnum((unsigned char)s[i])||s[i]=='_') i++;
            if(jq_addtok(l,JT_ID,s+st,(size_t)(i-st),st)) return -1;
            continue;
        }
        return -1;
    }
    return jq_addtok(l,JT_EOF,NULL,0,i);
}
static JqTok *jq_cur(JqLex *l) { return &l->t[l->i]; }
static int jq_is(JqLex *l,JqTokKind k) { return jq_cur(l)->k==k; }
static int jq_kw(JqLex *l,const char *w) { return jq_is(l,JT_ID)&&strcasecmp(jq_cur(l)->s,w)==0; }
static int jq_takekw(JqLex *l,const char *w) { if(!jq_kw(l,w)) return 0; l->i++; return 1; }
static int jq_new(JqAst *a,JqNodeKind k) {
    int id=a->count++; if(id>=JQ_MAX_NODES) { a->count--; return -1; }
    memset(&a->n[id],0,sizeof(a->n[id])); a->n[id].k=k; a->n[id].a=a->n[id].b=-1; return id;
}
static int jq_path(JqLex *l,JqPath *p,int allow_at) {
    if(!jq_is(l,JT_DOLLAR)) return -1;
    l->i++; memset(p,0,sizeof(*p));
    while(p->n<JQ_MAX_SEGS) {
        JqSeg *g;
        if(jq_is(l,JT_DOT)) {
            l->i++; if(!jq_is(l,JT_ID)&&!jq_is(l,JT_STR)) return -1;
            g=&p->s[p->n++]; memset(g,0,sizeof(*g)); g->k=JS_KEY;
            snprintf(g->key,sizeof(g->key),"%s",jq_cur(l)->s); l->i++; continue;
        }
        if(jq_is(l,JT_LB)) {
            l->i++;
            if(jq_is(l,JT_RB)) { g=&p->s[p->n++]; memset(g,0,sizeof(*g)); g->k=JS_LISTMARK; l->i++; continue; }
            if(jq_is(l,JT_STAR)|| (allow_at&&jq_is(l,JT_AT))) {
                g=&p->s[p->n++]; memset(g,0,sizeof(*g)); g->k=jq_is(l,JT_STAR)?JS_STAR:JS_AT; l->i++;
                if(!jq_is(l,JT_RB)) return -1;
                l->i++; continue;
            }
            if(jq_is(l,JT_NUM)) {
                double d=jq_cur(l)->n; if(d<0||floor(d)!=d||d>1000000) return -1;
                g=&p->s[p->n++]; memset(g,0,sizeof(*g)); g->k=JS_INDEX; g->ix=(int)d; l->i++;
                if(!jq_is(l,JT_RB)) return -1;
                l->i++; continue;
            }
            return -1;
        }
        break;
    }
    return 0;
}
static int jq_value(JqLex *l,FlatValue *v) {
    memset(v,0,sizeof(*v));
    if(jq_is(l,JT_STR)) { flat_value_set_str_inline(v,jq_cur(l)->s,strlen(jq_cur(l)->s)); l->i++; return 0; }
    if(jq_is(l,JT_NUM)) { flat_value_set_number(v,jq_cur(l)->n); l->i++; return 0; }
    if(jq_takekw(l,"true")) return flat_value_set_bool(v,1);
    if(jq_takekw(l,"false")) return flat_value_set_bool(v,0);
    if(jq_takekw(l,"null")) return flat_value_set_null(v);
    return -1;
}
static int jq_expr(JqLex*,JqAst*);
static int jq_pred(JqLex *l,JqAst *a) {
    int id,negated=0; JqNode *n;
    if(jq_is(l,JT_LP)) { l->i++; id=jq_expr(l,a); if(id<0||!jq_is(l,JT_RP)) return -1; l->i++; return id; }
    id=jq_new(a,JN_EXISTS); if(id<0) return -1; n=&a->n[id];
    if(jq_path(l,&n->path,0)) return -1;
    if(jq_is(l,JT_EOF)||jq_is(l,JT_RP)||jq_kw(l,"and")||jq_kw(l,"or")) return id;
    if(jq_takekw(l,"not")) {
        if(!(jq_kw(l,"in")||jq_kw(l,"has")||jq_kw(l,"contains")||jq_kw(l,"starts")||jq_kw(l,"ends")||jq_kw(l,"type"))) return -1;
        negated=1;
    }
    if(jq_takekw(l,"between")) { if(negated) return -1;
        n->k=JN_BETWEEN;
        if(!jq_is(l,JT_NUM)) return -1;
        n->x=jq_cur(l)->n; l->i++;
        if(!jq_takekw(l,"to")||!jq_is(l,JT_NUM)) return -1;
        n->y=jq_cur(l)->n; l->i++; return id;
    }
    if(jq_is(l,JT_OP)) {
        if(negated) return -1;
        n->k=JN_CMP; jq_copy_text(n->op,sizeof(n->op),jq_cur(l)->s); l->i++;
        if(jq_value(l,&n->vals[0])) return -1;
        n->val_n=1; return id;
    }
    if(jq_takekw(l,"is")) {
        if(negated) return -1;
        n->k=JN_IS;
        if(jq_takekw(l,"not")) { if(!jq_takekw(l,"null")) return -1; n->flag=1; strcpy(n->word,"null"); }
        else if(jq_takekw(l,"null")) strcpy(n->word,"null");
        else if(jq_takekw(l,"true")) strcpy(n->word,"true");
        else if(jq_takekw(l,"false")) strcpy(n->word,"false"); else return -1;
        return id;
    }
    if(jq_takekw(l,"len")) {
        if(negated) return -1;
        n->k=JN_LEN;
        if(jq_is(l,JT_OP)) { jq_copy_text(n->op,sizeof(n->op),jq_cur(l)->s); l->i++; } else return -1;
        if(!jq_is(l,JT_NUM)) return -1;
        n->x=jq_cur(l)->n; l->i++;
        if(n->path.n && n->path.s[n->path.n-1].k==JS_LISTMARK) { n->path.n--; n->flag=1; }
        return id;
    }
    if(jq_takekw(l,"in")||jq_takekw(l,"has")) {
        int ishas=0; n->k=JN_IN;
        if(strcasecmp(l->t[l->i-1].s,"has")==0) { n->k=JN_HAS; ishas=1; }
        n->negate=negated;
        if(ishas&&jq_takekw(l,"all")) n->flag=1;
        if(!jq_is(l,JT_LB)) {
            if(!ishas || jq_value(l,&n->vals[0])!=0) return -1;
            n->val_n=1; return id;
        }
        l->i++;
        while(!jq_is(l,JT_RB)) {
            if(n->val_n>=32||jq_value(l,&n->vals[n->val_n++])) return -1;
            if(jq_is(l,JT_COMMA)) l->i++; else if(!jq_is(l,JT_RB)) return -1;
        }
        l->i++; return id;
    }
    if(jq_takekw(l,"contains")||jq_takekw(l,"starts")||jq_takekw(l,"ends")) {
        n->negate=negated;
        const char *w=l->t[l->i-1].s;
        n->k=JN_CONTAINS;
        if(!strcasecmp(w,"starts")) { n->k=JN_STARTS; if(!jq_takekw(l,"with")) return -1; }
        if(!strcasecmp(w,"ends")) { n->k=JN_ENDS; if(!jq_takekw(l,"with")) return -1; }
        if(!jq_is(l,JT_STR)) return -1;
        n->vals[0].tag=VAL_STR_INLINE;
        flat_value_set_str_inline(&n->vals[0],jq_cur(l)->s,strlen(jq_cur(l)->s)); n->val_n=1; l->i++; return id;
    }
    if(jq_takekw(l,"type")) {
        n->negate=negated; n->k=JN_TYPE; if(!jq_is(l,JT_ID)) return -1;
        jq_copy_text(n->word,sizeof(n->word),jq_cur(l)->s); l->i++; return id;
    }
    return -1;
}
static int jq_not(JqLex*l,JqAst*a);
static int jq_and(JqLex*l,JqAst*a) {
    int x=jq_not(l,a); if(x<0)return -1;
    while(jq_takekw(l,"and")) { int y=jq_not(l,a),z=jq_new(a,JN_AND); if(y<0||z<0)return -1; a->n[z].a=x;a->n[z].b=y;x=z; }
    return x;
}
static int jq_or(JqLex*l,JqAst*a) {
    int x=jq_and(l,a); if(x<0)return -1;
    while(jq_takekw(l,"or")) { int y=jq_and(l,a),z=jq_new(a,JN_OR); if(y<0||z<0)return -1; a->n[z].a=x;a->n[z].b=y;x=z; }
    return x;
}
static int jq_not(JqLex*l,JqAst*a) {
    if(jq_takekw(l,"not")) { int x=jq_not(l,a),z=jq_new(a,JN_NOT); if(x<0||z<0)return -1; a->n[z].a=x; return z; }
    return jq_pred(l,a);
}
static int jq_expr(JqLex*l,JqAst*a) { return jq_or(l,a); }
static int jq_parse(const char *s,JqAst*a) {
    JqLex l; int x;
    memset(a,0,sizeof(*a));
    if(jq_lex(s,&l)||l.n<2) return -1;
    x=jq_expr(&l,a); if(x<0||!jq_is(&l,JT_EOF)) return -1; a->root=x; return 0;
}
static int jq_getstr(const FlatValue*v,const FlatStringPool*p,char*b,size_t z) {
    return flat_value_get_cstr(v,p,b,z);
}
static int jq_eq(const FlatValue*a,const FlatValue*b,const FlatStringPool*p) {
    if(a->tag==b->tag) return flat_value_equals(a,b,p);
    if((a->tag==VAL_STR_INLINE||a->tag==VAL_STR_REF)&&(b->tag==VAL_STR_INLINE||b->tag==VAL_STR_REF)) return flat_value_equals(a,b,p);
    return 0;
}
static int jq_path_values(const FlatValue*root,const JqPath*p,const JqContext*ctx,
                          FlatCollectionPool*c,FlatValue **out,int *outn) {
    FlatValue *cur=NULL,*next=NULL,*swap;
    size_t cap=0,next_cap=0;
    int cn=1,si,i,j,nn,wo=0;
    if(!root||!out||!outn)return -1;
    *out=NULL; *outn=0;
    if(jq_reserve((void**)&cur,&cap,1,sizeof(*cur))!=0) goto alloc_fail;
    cur[0]=*root;
    for(si=0;si<p->n;si++) {
        JqSeg*g=(JqSeg*)&p->s[si]; nn=0;
#define JQ_APPEND_PATH_VALUE(value_) do { \
            if(nn==INT_MAX || jq_reserve((void**)&next,&next_cap,(size_t)nn+1,sizeof(*next))!=0) goto alloc_fail; \
            next[nn++]=(value_); \
        } while(0)
        if(g->k==JS_LISTMARK) {
            for(i=0;i<cn;i++) if(cur[i].tag==VAL_LIST) JQ_APPEND_PATH_VALUE(cur[i]);
        } else for(i=0;i<cn;i++) {
            FlatValue v=cur[i],got;
            if(g->k==JS_KEY&&v.tag==VAL_OBJECT) {
                if(flat_obj_get(c,v.u.coll_id,g->key,&got)==0) JQ_APPEND_PATH_VALUE(got);
            } else if(g->k==JS_INDEX&&v.tag==VAL_LIST) {
                if(flat_list_get(c,v.u.coll_id,g->ix,&got)==0) JQ_APPEND_PATH_VALUE(got);
            } else if((g->k==JS_STAR||g->k==JS_AT)&&v.tag==VAL_LIST) {
                int len=0,ix=-1; flat_list_len(c,v.u.coll_id,&len);
                if(ctx&&wo<ctx->n) ix=ctx->idx[wo];
                if(ix>=0) {
                    if(flat_list_get(c,v.u.coll_id,ix,&got)==0) JQ_APPEND_PATH_VALUE(got);
                } else for(j=0;j<len;j++)
                    if(flat_list_get(c,v.u.coll_id,j,&got)==0) JQ_APPEND_PATH_VALUE(got);
            }
        }
#undef JQ_APPEND_PATH_VALUE
        if(g->k==JS_STAR||g->k==JS_AT) wo++;
        cn=nn; if(!cn) break;
        swap=cur; cur=next; next=swap;
        { size_t t=cap; cap=next_cap; next_cap=t; }
    }
    free(next);
    if(!cn) { free(cur); return 1; }
    *out=cur; *outn=cn;
    return 0;
alloc_fail:
    free(cur); free(next);
    return -1;
}
static int jq_cmp(const FlatValue*v,const char*op,const FlatValue*r,const FlatStringPool*p) {
    if(!strcmp(op,"=")) return jq_eq(v,r,p);
    if(!strcmp(op,"!=")) return !jq_eq(v,r,p);
    if(v->tag!=VAL_NUMBER||r->tag!=VAL_NUMBER) return 0;
    { double a=flat_number_as_f64(v),b=flat_number_as_f64(r);
      if(!strcmp(op,">"))return a>b;
      if(!strcmp(op,"<"))return a<b;
      if(!strcmp(op,">="))return a>=b;
      if(!strcmp(op,"<="))return a<=b; }
    return 0;
}
static int jq_type(const FlatValue*v,const char*t) {
    if(!strcasecmp(t,"number"))return v->tag==VAL_NUMBER;
    if(!strcasecmp(t,"string"))return v->tag==VAL_STR_INLINE||v->tag==VAL_STR_REF;
    if(!strcasecmp(t,"bool")||!strcasecmp(t,"boolean"))return v->tag==VAL_BOOL;
    if(!strcasecmp(t,"null"))return v->tag==VAL_NULL;
    if(!strcasecmp(t,"list")||!strcasecmp(t,"array"))return v->tag==VAL_LIST;
    if(!strcasecmp(t,"object"))return v->tag==VAL_OBJECT;
    return 0;
}
static int jq_eval(const JqAst*a,int id,const FlatValue*root,FlatNativeCtx*ctx,const JqContext*wc) {
    const JqNode*n=&a->n[id]; FlatValue *vals; int vn=0,i,j,hit=0;
    if(n->k==JN_AND) { int left=jq_eval(a,n->a,root,ctx,wc); if(left<=0)return left; return jq_eval(a,n->b,root,ctx,wc); }
    if(n->k==JN_OR) { int left=jq_eval(a,n->a,root,ctx,wc); if(left<0)return left; if(left>0)return 1; return jq_eval(a,n->b,root,ctx,wc); }
    if(n->k==JN_NOT) { int value=jq_eval(a,n->a,root,ctx,wc); return value<0?value:!value; }
    vals=NULL;
    { int path_rc=jq_path_values(root,&n->path,wc,ctx->coll,&vals,&vn);
      if(path_rc<0)return -1;
      if(path_rc>0)return 0; }
    for(i=0;i<vn;i++) {
        FlatValue*v=&vals[i]; int ok=0;
        switch(n->k) {
        case JN_EXISTS: ok=1; break;
        case JN_CMP: ok=jq_cmp(v,n->op,&n->vals[0],ctx->pool); break;
        case JN_BETWEEN: ok=v->tag==VAL_NUMBER&&flat_number_as_f64(v)>=n->x&&flat_number_as_f64(v)<=n->y; break;
        case JN_IS:
            if(!strcmp(n->word,"null")) ok=n->flag?v->tag!=VAL_NULL:v->tag==VAL_NULL;
            else if(!strcmp(n->word,"true")) ok=v->tag==VAL_BOOL&&v->u.boolean;
            else ok=v->tag==VAL_BOOL&&!v->u.boolean;
            break;
        case JN_LEN: {
            int len=-1; char b[4096];
            if(n->flag&&v->tag==VAL_LIST) flat_list_len(ctx->coll,v->u.coll_id,&len);
            else if(!n->flag&&(v->tag==VAL_STR_INLINE||v->tag==VAL_STR_REF)&&jq_getstr(v,ctx->pool,b,sizeof b)==0) len=(int)strlen(b);
            if(len>=0) { double x=n->x; if(!strcmp(n->op,"="))ok=len==x;else if(!strcmp(n->op,"!="))ok=len!=x;else if(!strcmp(n->op,">"))ok=len>x;else if(!strcmp(n->op,"<"))ok=len<x;else if(!strcmp(n->op,">="))ok=len>=x;else if(!strcmp(n->op,"<="))ok=len<=x; }
            break;
        }
        case JN_IN: for(j=0;j<n->val_n;j++) if(jq_eq(v,&n->vals[j],ctx->pool)){ok=1;break;} break;
        case JN_HAS: if(v->tag==VAL_LIST) { int len=0,found=0;flat_list_len(ctx->coll,v->u.coll_id,&len);
            if(n->flag) { ok=1; for(j=0;j<n->val_n;j++){int f=0;for(int k=0;k<len;k++){FlatValue q;if(flat_list_get(ctx->coll,v->u.coll_id,k,&q)==0&&jq_eq(&q,&n->vals[j],ctx->pool)){f=1;break;}}if(!f){ok=0;break;}} }
            else { for(j=0;j<n->val_n;j++)for(int k=0;k<len;k++){FlatValue q;if(flat_list_get(ctx->coll,v->u.coll_id,k,&q)==0&&jq_eq(&q,&n->vals[j],ctx->pool))found=1;} ok=found; } } break;
        case JN_CONTAINS: case JN_STARTS: case JN_ENDS: if(v->tag==VAL_STR_INLINE||v->tag==VAL_STR_REF) {
            char b[4096],needle[256]; jq_getstr(v,ctx->pool,b,sizeof b); jq_getstr(&n->vals[0],ctx->pool,needle,sizeof needle);
            if(n->k==JN_CONTAINS)ok=strstr(b,needle)!=NULL;else if(n->k==JN_STARTS)ok=strncmp(b,needle,strlen(needle))==0;else {size_t bl=strlen(b),nl=strlen(needle);ok=bl>=nl&&strcmp(b+bl-nl,needle)==0;}
        } break;
        case JN_TYPE: ok=jq_type(v,n->word); break;
        default: break;
        }
        if(ok) { hit=1; break; }
    }
    if(n->negate && (n->k==JN_IN||n->k==JN_HAS||n->k==JN_CONTAINS||
                     n->k==JN_STARTS||n->k==JN_ENDS||n->k==JN_TYPE)) {
        free(vals);
        return !hit;
    }
    free(vals);
    return hit;
}

static int jq_split_args(char *s,char **out,int want) {
    int d=0,q=0,esc=0,k=0; char qc=0; char *p,*start=s;
    for(p=s;;p++) {
        char ch=*p;
        if(q){if(!ch)return -1;if(esc)esc=0;else if(ch=='\\')esc=1;else if(ch==qc)q=0;continue;}
        if(ch=='"'||ch=='\'') { q=1; qc=ch; continue; }
        if(ch=='['||ch=='(')d++;else if(ch==']'||ch==')'){if(d)d--;}
        if((ch==','&&d==0)||ch=='\0') {
            if(k>=want)return -1;
            if(ch)*p='\0';
            out[k++]=flat_native_trim(start);
            if(!ch)break;
            start=p+1;
        }
    }
    return k==want?0:-1;
}
static int jq_get_text_arg(FlatNativeCtx *ctx,const char *expr,char *out,size_t cap) {
    FlatValue v; size_t n=0; const uint8_t *p;
    if(flat_native_parse_expr(ctx,expr,&v)!=0) return -1;
    if(v.tag==VAL_STR_INLINE) { if(v.u.ins.len>=cap)return -1; memcpy(out,v.u.ins.bytes,v.u.ins.len); out[v.u.ins.len]=0; return 0; }
    if(v.tag==VAL_STR_REF) { p=flat_pool_read(ctx->pool,v.u.ref_id,&n); if(!p||n>=cap)return -1; memcpy(out,p,n); out[n]=0; return 0; }
    return -1;
}
typedef struct { FlatValue v; JqContext c; } JqCandidate;
static int jq_collect_at(const FlatValue *cur,const JqPath *p,int si,const JqContext *wc,
                         FlatNativeCtx *ctx,JqCandidate **out,size_t *n,size_t *capacity) {
    if(si>=p->n) {
        if(*n>=INT_MAX || jq_reserve((void**)out,capacity,*n+1,sizeof(**out))!=0)return -1;
        (*out)[*n].v=*cur; (*out)[*n].c=*wc; (*n)++; return 0;
    }
    {
        JqSeg *g=(JqSeg*)&p->s[si]; FlatValue v; int i,len;
        if(g->k==JS_KEY) {
            if(cur->tag==VAL_OBJECT&&flat_obj_get(ctx->coll,cur->u.coll_id,g->key,&v)==0)
                return jq_collect_at(&v,p,si+1,wc,ctx,out,n,capacity);
        } else if(g->k==JS_INDEX) {
            if(cur->tag==VAL_LIST&&flat_list_get(ctx->coll,cur->u.coll_id,g->ix,&v)==0)
                return jq_collect_at(&v,p,si+1,wc,ctx,out,n,capacity);
        } else if(g->k==JS_AT||g->k==JS_STAR) {
            if(cur->tag!=VAL_LIST)return 0;
            flat_list_len(ctx->coll,cur->u.coll_id,&len);
            for(i=0;i<len;i++) {
                JqContext next=*wc;
                if(next.n>=JQ_MAX_SEGS)return -1;
                next.idx[next.n++]=i;
                if(flat_list_get(ctx->coll,cur->u.coll_id,i,&v)==0 &&
                   jq_collect_at(&v,p,si+1,&next,ctx,out,n,capacity)!=0)return -1;
            }
        } else if(g->k==JS_LISTMARK) {
            if(cur->tag==VAL_LIST)return jq_collect_at(cur,p,si+1,wc,ctx,out,n,capacity);
        }
    }
    return 0;
}
static int jq_path_wildcards(const JqPath *p) {
    int i,n=0; for(i=0;i<p->n;i++) if(p->s[i].k==JS_STAR||p->s[i].k==JS_AT) n++;
    return n;
}
static int jq_find_count_path(const JqAst*a,int id,JqPath*out,int *best) {
    const JqNode*n=&a->n[id];
    if(n->k==JN_AND||n->k==JN_OR) {
        jq_find_count_path(a,n->a,out,best);
        jq_find_count_path(a,n->b,out,best);
        return 0;
    }
    if(n->k==JN_NOT) return jq_find_count_path(a,n->a,out,best);
    if(jq_path_wildcards(&n->path)>*best) { *out=n->path; *best=jq_path_wildcards(&n->path); }
    return 0;
}
static int jq_run(FlatNativeCtx *ctx,int mode) {
    char buf[8192],*parts[3],query[4096],ret[1024];
    FlatValue root; JqAst *ast=NULL; JqPath rp,fp; JqCandidate *cand=NULL; FlatValue *results=NULL;
    size_t cn=0,cand_cap=0,result_cap=0; int i,matches=0,best=0; uint32_t lid;
    if(!ctx->out||!ctx->io_status||!ctx->coll||!ctx->inner){return -1;}
    *ctx->io_status=FLAT_IO_OK;
    ast=(JqAst*)calloc(1,sizeof(*ast));
    if(!ast) goto fail;
    snprintf(buf,sizeof(buf),"%s",ctx->inner);
    if(jq_split_args(buf,parts,mode==1?3:2)!=0 ||
       flat_native_parse_rhs(ctx,parts[0],&root)!=0) goto fail;
    if(root.tag!=VAL_OBJECT&&root.tag!=VAL_LIST) goto fail_root;
    if(jq_get_text_arg(ctx,parts[1],query,sizeof(query))!=0||jq_parse(query,ast)!=0) goto fail_root;
    if(mode==0) {
        int ok=jq_eval(ast,ast->root,&root,ctx,NULL);
        flat_native_parse_rhs_release(ctx,&root);
        free(ast); ast=NULL;
        if(ok<0) goto fail;
        return flat_value_set_bool(ctx->out,ok);
    }
    if(mode==1) {
        if(jq_get_text_arg(ctx,parts[2],ret,sizeof(ret))!=0) goto fail_root;

    }
    if(mode==2) {
        if(jq_find_count_path(ast,ast->root,&fp,&best)!=0) goto fail_root;
        /* Count candidates at the deepest wildcard-bearing path. */
        rp=fp; for(i=0;i<rp.n;i++) if(rp.s[i].k==JS_STAR) rp.s[i].k=JS_AT;
    } else {

    }
    if(mode==1) {
        JqLex lex;
        if(jq_lex(ret,&lex)!=0 || jq_path(&lex,&rp,1)!=0 || !jq_is(&lex,JT_EOF)) goto fail_root;
        if(rp.n==0) {
            { int matched=jq_eval(ast,ast->root,&root,ctx,NULL);
              if(matched<0) goto fail_root;
              if(matched) { if(jq_reserve((void**)&results,&result_cap,(size_t)matches+1,sizeof(*results))!=0)goto fail_root; results[matches++]=root; } }
        } else {
            if(jq_collect_at(&root,&rp,0,&(JqContext){{0},0},ctx,&cand,&cn,&cand_cap)!=0)goto fail_root;
            for(i=0;i<(int)cn;i++) { int matched=jq_eval(ast,ast->root,&root,ctx,&cand[i].c);
                if(matched<0)goto fail_root;
                if(matched) { if(jq_reserve((void**)&results,&result_cap,(size_t)matches+1,sizeof(*results))!=0)goto fail_root; results[matches++]=cand[i].v; } }
        }
    } else {
        if(jq_collect_at(&root,&rp,0,&(JqContext){{0},0},ctx,&cand,&cn,&cand_cap)!=0)goto fail_root;
        for(i=0;i<(int)cn;i++) { int matched=jq_eval(ast,ast->root,&root,ctx,&cand[i].c); if(matched<0)goto fail_root; if(matched)matches++; }
    }
    if(mode==2) {
        flat_native_parse_rhs_release(ctx,&root);
        free(ast); free(cand); free(results);
        return flat_value_set_number(ctx->out,(double)matches);
    }
    if(matches==0) {
        if(flat_list_empty(ctx->coll,ctx->pool,&lid)!=0) {
            flat_native_parse_rhs_release(ctx,&root);
            goto fail;
        }
    } else if(flat_list_build(ctx->coll,ctx->pool,results,matches,&lid)!=0) {
        flat_native_parse_rhs_release(ctx,&root);
        goto fail;
    }
    flat_native_parse_rhs_release(ctx,&root);
    free(ast); free(cand); free(results);
    return flat_value_set_list(ctx->out,lid);
fail_root:
    flat_native_parse_rhs_release(ctx,&root);
fail:
    free(ast); free(cand); free(results);
    *ctx->io_status=FLAT_IO_ERR; return -1;
}
int flat_native_json_check(FlatNativeCtx *ctx) { return jq_run(ctx,0); }
int flat_native_json_find(FlatNativeCtx *ctx) { return jq_run(ctx,1); }
int flat_native_json_count(FlatNativeCtx *ctx) { return jq_run(ctx,2); }

static int jq_index_node_safe(const JqNode *node) {
    int i;
    if (!node || node->k != JN_CMP || strcmp(node->op, "=") != 0 || node->val_n != 1)
        return 0;
    for (i = 0; i < node->path.n; ++i)
        if (node->path.s[i].k != JS_KEY) return 0;
    return node->vals[0].tag == VAL_STR_INLINE ||
           node->vals[0].tag == VAL_NUMBER || node->vals[0].tag == VAL_BOOL;
}

size_t flat_json_query_node_count(const void *plan) {
    const JqAst *ast = (const JqAst *)plan;
    return ast ? (size_t)ast->count : 0;
}

int flat_json_query_root_node(const void *plan) {
    const JqAst *ast = (const JqAst *)plan;
    return ast ? ast->root : -1;
}

int flat_json_query_node_info(const void *plan, size_t node,
                              int *kind, int *left, int *right) {
    const JqAst *ast = (const JqAst *)plan;
    if (!ast || node >= (size_t)ast->count || !kind || !left || !right) return 0;
    switch (ast->n[node].k) {
        case JN_AND: *kind = 1; break;
        case JN_OR: *kind = 2; break;
        case JN_NOT: *kind = 3; break;
        case JN_EXISTS: *kind = 4; break;
        case JN_CMP: *kind = 5; break;
        default: *kind = 0; break;
    }
    *left = ast->n[node].a;
    *right = ast->n[node].b;
    return 1;
}

int flat_json_query_index_hint_at_node(const void *plan, size_t node_id,
                                       char *path, size_t path_cap,
                                       int *value_type, char *string_value,
                                       size_t string_cap, size_t *string_len,
                                       double *number_value, int *bool_value) {
    const JqAst *ast = (const JqAst *)plan;
    const JqNode *node;
    size_t used = 0;
    int i;
    if (!ast || node_id >= (size_t)ast->count || !path || !path_cap ||
        !value_type || !string_len || !number_value || !bool_value) return 0;
    node = &ast->n[node_id];
    if (!jq_index_node_safe(node)) return 0;
    for (i = 0; i < node->path.n; ++i) {
        size_t n = strlen(node->path.s[i].key);
        if (used + (i ? 1 : 0) + n >= path_cap) return 0;
        if (i) path[used++] = '.';
        memcpy(path + used, node->path.s[i].key, n);
        used += n;
    }
    if (node->path.n == 0) { if (path_cap < 2) return 0; path[used++] = '$'; }
    path[used] = '\0';
    *string_len = 0;
    if (node->vals[0].tag == VAL_STR_INLINE) {
        size_t n = node->vals[0].u.ins.len;
        if (!string_value || n > string_cap) return 0;
        if (n) memcpy(string_value, node->vals[0].u.ins.bytes, n);
        *string_len = n; *value_type = 1;
    } else if (node->vals[0].tag == VAL_NUMBER) {
        *number_value = flat_number_as_f64(&node->vals[0]);
        if (!isfinite(*number_value)) return 0;
        *value_type = 2;
    } else {
        *bool_value = node->vals[0].u.boolean ? 1 : 0;
        *value_type = 3;
    }
    return 1;
}

static size_t jq_collect_index_nodes(const JqAst *ast, int id,
                                     const JqNode **out, size_t cap) {
    const JqNode *node;
    size_t n = 0;
    if (!ast || id < 0 || id >= ast->count || !out || !cap) return 0;
    node = &ast->n[id];
    if (node->k == JN_AND) {
        n = jq_collect_index_nodes(ast, node->a, out, cap);
        if (n < cap) n += jq_collect_index_nodes(ast, node->b, out + n, cap - n);
    } else if (jq_index_node_safe(node)) {
        out[0] = node;
        n = 1;
    }
    /* OR and NOT are deliberately opaque: narrowing from either branch can
     * omit valid matches. */
    return n;
}

size_t flat_json_query_index_hint_count(const void *plan) {
    const JqNode *nodes[32];
    return jq_collect_index_nodes((const JqAst *)plan,
                                  plan ? ((const JqAst *)plan)->root : -1,
                                  nodes, 32);
}

int flat_json_query_index_hint_at(const void *plan, size_t ordinal,
                                  char *path, size_t path_cap,
                                  int *value_type, char *string_value,
                                  size_t string_cap, size_t *string_len,
                                  double *number_value, int *bool_value) {
    const JqNode *nodes[32], *node;
    size_t count, used = 0;
    int i;
    const JqAst *ast = (const JqAst *)plan;
    if (!ast || !path || !path_cap || !value_type || !string_len ||
        !number_value || !bool_value) return 0;
    count = jq_collect_index_nodes(ast, ast->root, nodes, 32);
    if (ordinal >= count) return 0;
    node = nodes[ordinal];
    for (i = 0; i < node->path.n; ++i) {
        size_t n = strlen(node->path.s[i].key);
        if (used + (i ? 1 : 0) + n >= path_cap) return 0;
        if (i) path[used++] = '.';
        memcpy(path + used, node->path.s[i].key, n);
        used += n;
    }
    if (node->path.n == 0) { if (path_cap < 2) return 0; path[used++] = '$'; }
    path[used] = '\0';
    *string_len = 0;
    if (node->vals[0].tag == VAL_STR_INLINE) {
        size_t n = node->vals[0].u.ins.len;
        if (!string_value || n > string_cap) return 0;
        if (n) memcpy(string_value, node->vals[0].u.ins.bytes, n);
        *string_len = n; *value_type = 1;
    } else if (node->vals[0].tag == VAL_NUMBER) {
        *number_value = flat_number_as_f64(&node->vals[0]);
        if (!isfinite(*number_value)) return 0;
        *value_type = 2;
    } else {
        *bool_value = node->vals[0].u.boolean ? 1 : 0;
        *value_type = 3;
    }
    return 1;
}

int flat_json_query_index_hint(const void *plan, char *path, size_t path_cap,
                               int *value_type, char *string_value,
                               size_t string_cap, size_t *string_len,
                               double *number_value, int *bool_value) {
    return flat_json_query_index_hint_at(plan, 0, path, path_cap, value_type,
                                         string_value, string_cap, string_len,
                                         number_value, bool_value);
}

/* Union planning is deliberately narrow: find exactly one OR reachable only
 * through AND ancestors, and require each OR arm to contain a safe equality
 * reachable only through AND nodes. Other predicates remain residual filters. */
static int jq_find_union_or(const JqAst *ast, int id, int *or_id, int *count) {
    const JqNode *node;
    if (!ast || id < 0 || id >= ast->count) return 0;
    node = &ast->n[id];
    if (node->k == JN_OR) { *or_id = id; (*count)++; return 1; }
    if (node->k == JN_AND) {
        jq_find_union_or(ast, node->a, or_id, count);
        jq_find_union_or(ast, node->b, or_id, count);
    }
    return 1;
}

static size_t jq_collect_branch_hints(const JqAst *ast, int id,
                                     const JqNode **out, size_t cap) {
    const JqNode *node;
    size_t n = 0;
    if (!ast || id < 0 || id >= ast->count || !out || !cap) return 0;
    node = &ast->n[id];
    if (jq_index_node_safe(node)) { out[0] = node; return 1; }
    if (node->k == JN_AND) {
        n = jq_collect_branch_hints(ast, node->a, out, cap);
        if (n < cap) n += jq_collect_branch_hints(ast, node->b, out + n, cap - n);
    }
    return n;
}

size_t flat_json_query_index_union_branch_count(const void *plan) {
    const JqAst *ast = (const JqAst *)plan;
    int or_id = -1, count = 0;
    if (!ast || !jq_find_union_or(ast, ast->root, &or_id, &count) || count != 1)
        return 0;
    {
        const JqNode *hints[32];
        if (!jq_collect_branch_hints(ast, ast->n[or_id].a, hints, 32) ||
            !jq_collect_branch_hints(ast, ast->n[or_id].b, hints, 32)) return 0;
    }
    return 2;
}

size_t flat_json_query_index_union_hint_count(const void *plan, size_t branch) {
    const JqAst *ast = (const JqAst *)plan;
    const JqNode *hints[32];
    int or_id = -1, count = 0;
    if (!ast || branch > 1 || !jq_find_union_or(ast, ast->root, &or_id, &count) || count != 1) return 0;
    return jq_collect_branch_hints(ast, branch == 0 ? ast->n[or_id].a : ast->n[or_id].b, hints, 32);
}

int flat_json_query_index_union_hint_at(const void *plan, size_t branch, size_t ordinal,
                                        char *path, size_t path_cap,
                                        int *value_type, char *string_value,
                                        size_t string_cap, size_t *string_len,
                                        double *number_value, int *bool_value) {
    const JqAst *ast = (const JqAst *)plan;
    const JqNode *node, *hints[32];
    size_t hint_count;
    int or_id = -1, count = 0, i;
    size_t used = 0;
    if (!ast || branch > 1 || !path || !path_cap || !value_type || !string_len ||
        !number_value || !bool_value || !jq_find_union_or(ast, ast->root, &or_id, &count) ||
        count != 1) return 0;
    hint_count = jq_collect_branch_hints(ast, branch == 0 ? ast->n[or_id].a : ast->n[or_id].b, hints, 32);
    if (ordinal >= hint_count) return 0;
    node = hints[ordinal];
    for (i = 0; i < node->path.n; ++i) {
        size_t n = strlen(node->path.s[i].key);
        if (used + (i ? 1 : 0) + n >= path_cap) return 0;
        if (i) path[used++] = '.';
        memcpy(path + used, node->path.s[i].key, n); used += n;
    }
    if (node->path.n == 0) { if (path_cap < 2) return 0; path[used++] = '$'; }
    path[used] = '\0'; *string_len = 0;
    if (node->vals[0].tag == VAL_STR_INLINE) {
        size_t n = node->vals[0].u.ins.len;
        if (!string_value || n > string_cap) return 0;
        if (n) memcpy(string_value, node->vals[0].u.ins.bytes, n);
        *string_len = n; *value_type = 1;
    } else if (node->vals[0].tag == VAL_NUMBER) {
        *number_value = flat_number_as_f64(&node->vals[0]);
        if (!isfinite(*number_value)) return 0;
        *value_type = 2;
    } else {
        *bool_value = node->vals[0].u.boolean ? 1 : 0; *value_type = 3;
    }
    return 1;
}

static int jq_utf8_valid(const unsigned char *s, size_t n) {
    size_t i = 0;
    while (i < n) {
        unsigned char c = s[i++];
        if (c < 0x80) continue;
        if (c >= 0xc2 && c <= 0xdf) {
            if (i >= n || (s[i++] & 0xc0) != 0x80) return 0;
        } else if (c >= 0xe0 && c <= 0xef) {
            unsigned char c1, c2;
            if (i + 1 >= n) return 0;
            c1 = s[i++]; c2 = s[i++];
            if ((c1 & 0xc0) != 0x80 || (c2 & 0xc0) != 0x80 ||
                (c == 0xe0 && c1 < 0xa0) || (c == 0xed && c1 >= 0xa0)) return 0;
        } else if (c >= 0xf0 && c <= 0xf4) {
            unsigned char c1, c2, c3;
            if (i + 2 >= n) return 0;
            c1 = s[i++]; c2 = s[i++]; c3 = s[i++];
            if ((c1 & 0xc0) != 0x80 || (c2 & 0xc0) != 0x80 ||
                (c3 & 0xc0) != 0x80 || (c == 0xf0 && c1 < 0x90) ||
                (c == 0xf4 && c1 >= 0x90)) return 0;
        } else return 0;
    }
    return 1;
}

/* Parse valid JSON without changing its type. If the bytes are not JSON,
 * accept valid UTF-8 text as a JSON STRING. Embedded NUL and invalid UTF-8
 * are treated as binary and deliberately remain non-queryable. Returns
 * 0=parsed, 1=not queryable, -1=allocation failure. */
int flat_json_query_parse_value(const void *bytes, size_t len,
                                FlatStringPool *pool, FlatCollectionPool *coll,
                                FlatValue *out) {
    const unsigned char *src = (const unsigned char *)bytes;
    char *raw = NULL, *quoted = NULL;
    size_t i, used, cap;
    static const char hex[] = "0123456789abcdef";
    int parsed, only_json_ws = 1;
    if ((!bytes && len) || !pool || !coll || !out || len == SIZE_MAX) return 1;
    if (len && memchr(bytes, 0, len)) return 1;
    if (!jq_utf8_valid(src, len)) return 1;
    raw = (char *)malloc(len + 1);
    if (!raw) return -1;
    if (len) memcpy(raw, bytes, len);
    raw[len] = '\0';
    for (i = 0; i < len; ++i) {
        if (src[i] != ' ' && src[i] != '\t' && src[i] != '\r' && src[i] != '\n') {
            only_json_ws = 0; break;
        }
    }
    /* flat_json_parse intentionally maps an empty/blank input to NULL for
     * the general json.parse API. DBLM's plain-text fallback must instead
     * preserve blank bytes as a STRING. */
    parsed = only_json_ws ? -1 : flat_json_parse(raw, out, pool, coll);
    if (parsed == 0) { free(raw); return 0; }
    if (len > (SIZE_MAX - 3) / 6) { free(raw); return 1; }
    cap = len * 6 + 3;
    quoted = (char *)malloc(cap);
    if (!quoted) { free(raw); return -1; }
    used = 0; quoted[used++] = '"';
    for (i = 0; i < len; ++i) {
        unsigned char c = src[i];
        if (c == '"' || c == '\\') { quoted[used++] = '\\'; quoted[used++] = (char)c; }
        else if (c < 0x20) {
            quoted[used++] = '\\'; quoted[used++] = 'u'; quoted[used++] = '0';
            quoted[used++] = '0'; quoted[used++] = hex[c >> 4]; quoted[used++] = hex[c & 15];
        } else quoted[used++] = (char)c;
    }
    quoted[used++] = '"'; quoted[used] = '\0';
    parsed = flat_json_parse(quoted, out, pool, coll);
    free(quoted); free(raw);
    return parsed == 0 ? 0 : 1;
}

/* Shared evaluator entry point for DBLM. Each candidate JSON document is
 * parsed into short-lived pools so a large LMDB scan does not grow the VM's
 * long-lived collection/string pools. */
void *flat_json_query_compile(const char *expression) {
    JqAst *ast;
    if (!expression) return NULL;
    ast = (JqAst *)calloc(1, sizeof(*ast));
    if (!ast) return NULL;
    if (jq_parse(expression, ast) != 0) {
        free(ast);
        return NULL;
    }
    return ast;
}

int flat_json_query_match(FlatNativeCtx *ctx, const void *plan,
                          const void *json, size_t json_len, int *out_match) {
    FlatNativeCtx local;
    FlatStringPool *pool = NULL;
    FlatCollectionPool *coll = NULL;
    FlatValue root;
    int rc = -1, matched;
    if (!ctx || !plan || (!json && json_len) || !out_match || json_len == SIZE_MAX)
        return -2;
    *out_match = 0;
    pool = flat_pool_create();
    coll = flat_coll_create();
    if (!pool || !coll) { rc = -2; goto done; }
    local = *ctx;
    local.pool = pool;
    local.coll = coll;
    {
        int parse_rc = flat_json_query_parse_value(json, json_len, pool, coll, &root);
        if (parse_rc < 0) { rc = -2; goto done; }
        if (parse_rc > 0) { rc = 0; goto done; }
    }
    matched = jq_eval((const JqAst *)plan, ((const JqAst *)plan)->root,
                      &root, &local, NULL);
    if (matched < 0) { rc = -2; goto done; }
    *out_match = matched;
    rc = 0;
done:
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}


/* FLJ1 evaluator: query values remain non-owning views into the original
 * binary document. Only expression literals are FlatValues. */
typedef struct {
    FlatJsonBinaryValue value;
} JqBinaryCandidate;

static int jq_binary_reserve(JqBinaryCandidate **items, size_t *capacity,
                             size_t needed) {
    return jq_reserve((void **)items, capacity, needed, sizeof(**items));
}

static int jq_binary_number(const FlatJsonBinaryValue *value, double *out) {
    uint8_t number_class, storage;
    uint64_t bits;
    if (!out || flat_json_binary_number_parts(value, &number_class,
                                               &storage, &bits) != 0)
        return -1;
    (void)number_class;
    switch (storage) {
    case FLAT_NUM_STOR_F64:
        memcpy(out, &bits, sizeof(*out));
        return 0;
    case FLAT_NUM_STOR_F32: {
        uint32_t raw = (uint32_t)bits;
        float f;
        memcpy(&f, &raw, sizeof(f));
        *out = (double)f;
        return 0;
    }
    case FLAT_NUM_STOR_U8: *out = (double)(uint8_t)bits; return 0;
    case FLAT_NUM_STOR_U16: *out = (double)(uint16_t)bits; return 0;
    case FLAT_NUM_STOR_U32: *out = (double)(uint32_t)bits; return 0;
    case FLAT_NUM_STOR_U64: *out = (double)bits; return 0;
    case FLAT_NUM_STOR_S8: *out = (double)(int8_t)(uint8_t)bits; return 0;
    case FLAT_NUM_STOR_S16: *out = (double)(int16_t)(uint16_t)bits; return 0;
    case FLAT_NUM_STOR_S32: *out = (double)(int32_t)(uint32_t)bits; return 0;
    case FLAT_NUM_STOR_S64: *out = (double)(int64_t)bits; return 0;
    default: return -1;
    }
}

static int jq_binary_literal_string(const FlatValue *literal,
                                    const FlatStringPool *pool,
                                    const char **bytes, size_t *length) {
    if (!literal || !bytes || !length) return -1;
    if (literal->tag == VAL_STR_INLINE) {
        *bytes = literal->u.ins.bytes;
        *length = literal->u.ins.len;
        return 0;
    }
    if (literal->tag == VAL_STR_REF) {
        *bytes = (const char *)flat_pool_read(pool, literal->u.ref_id, length);
        return *bytes || !*length ? 0 : -1;
    }
    return -1;
}

static int jq_binary_equal_literal(const FlatJsonBinaryValue *value,
                                   const FlatValue *literal,
                                   const FlatStringPool *pool) {
    FlatJsonBinaryType type;
    if (flat_json_binary_type(value, &type) != 0) return 0;
    if (type == FLAT_JSON_BINARY_NULL) return literal->tag == VAL_NULL;
    if (type == FLAT_JSON_BINARY_BOOL) {
        int b = 0;
        return literal->tag == VAL_BOOL &&
               flat_json_binary_bool(value, &b) == 0 &&
               b == !!literal->u.boolean;
    }
    if (type == FLAT_JSON_BINARY_NUMBER) {
        double a, b;
        return literal->tag == VAL_NUMBER &&
               jq_binary_number(value, &a) == 0 &&
               (b = flat_number_as_f64(literal), a == b);
    }
    if (type == FLAT_JSON_BINARY_STRING) {
        const char *a, *b;
        size_t an, bn;
        return (literal->tag == VAL_STR_INLINE || literal->tag == VAL_STR_REF) &&
               flat_json_binary_string(value, &a, &an) == 0 &&
               jq_binary_literal_string(literal, pool, &b, &bn) == 0 &&
               an == bn && (!an || memcmp(a, b, an) == 0);
    }
    return 0;
}

static int jq_binary_path_values(const FlatJsonBinaryValue *root,
                                 const JqPath *path, const JqContext *context,
                                 JqBinaryCandidate **out, int *out_count) {
    JqBinaryCandidate *current = NULL, *next = NULL, *swap;
    size_t current_capacity = 0, next_capacity = 0;
    int current_count = 1, segment_index, i, next_count, wildcard_ordinal = 0;
    if (!root || !path || !out || !out_count) return -1;
    *out = NULL;
    *out_count = 0;
    if (jq_binary_reserve(&current, &current_capacity, 1) != 0) goto alloc_fail;
    current[0].value = *root;
    for (segment_index = 0; segment_index < path->n; ++segment_index) {
        const JqSeg *segment = &path->s[segment_index];
        next_count = 0;
        for (i = 0; i < current_count; ++i) {
            FlatJsonBinaryValue candidate = current[i].value, child;
            FlatJsonBinaryType type;
            if (flat_json_binary_type(&candidate, &type) != 0) goto invalid;
            if (segment->k == JS_KEY && type == FLAT_JSON_BINARY_OBJECT) {
                size_t key_len = strlen(segment->key);
                int found = flat_json_binary_object_get(&candidate, segment->key,
                                                         key_len, &child);
                if (found < 0) goto invalid;
                if (found == 0) {
                    if (jq_binary_reserve(&next, &next_capacity,
                                          (size_t)next_count + 1) != 0) goto alloc_fail;
                    next[next_count++].value = child;
                }
            } else if (segment->k == JS_INDEX && type == FLAT_JSON_BINARY_ARRAY) {
                uint64_t count;
                if (flat_json_binary_array_count(&candidate, &count) != 0) goto invalid;
                if ((uint64_t)segment->ix < count) {
                    if (flat_json_binary_array_get(&candidate,
                            (uint64_t)segment->ix, &child) != 0) goto invalid;
                    if (jq_binary_reserve(&next, &next_capacity,
                                          (size_t)next_count + 1) != 0) goto alloc_fail;
                    next[next_count++].value = child;
                }
            } else if (segment->k == JS_LISTMARK && type == FLAT_JSON_BINARY_ARRAY) {
                if (jq_binary_reserve(&next, &next_capacity,
                                      (size_t)next_count + 1) != 0) goto alloc_fail;
                next[next_count++].value = candidate;
            } else if ((segment->k == JS_STAR || segment->k == JS_AT) &&
                       type == FLAT_JSON_BINARY_ARRAY) {
                uint64_t count, first = 0, end, index;
                if (flat_json_binary_array_count(&candidate, &count) != 0) goto invalid;
                end = count;
                if (context && wildcard_ordinal < context->n) {
                    first = (uint64_t)context->idx[wildcard_ordinal];
                    end = first < count ? first + 1 : first;
                }
                for (index = first; index < end; ++index) {
                    if (flat_json_binary_array_get(&candidate, index, &child) != 0)
                        goto invalid;
                    if (jq_binary_reserve(&next, &next_capacity,
                                          (size_t)next_count + 1) != 0) goto alloc_fail;
                    next[next_count++].value = child;
                }
            }
        }
        if (segment->k == JS_STAR || segment->k == JS_AT) wildcard_ordinal++;
        swap = current; current = next; next = swap;
        { size_t capacity = current_capacity;
          current_capacity = next_capacity; next_capacity = capacity; }
        current_count = next_count;
        if (!current_count) break;
    }
    free(next);
    if (!current_count) { free(current); return 1; }
    *out = current;
    *out_count = current_count;
    return 0;
invalid:
    free(current); free(next); return -1;
alloc_fail:
    free(current); free(next); return -1;
}

static int jq_binary_string_operator(const FlatJsonBinaryValue *value,
                                     const JqNode *node,
                                     const FlatStringPool *pool) {
    const char *bytes, *needle;
    size_t length, needle_length, i;
    if (flat_json_binary_string(value, &bytes, &length) != 0 ||
        jq_binary_literal_string(&node->vals[0], pool, &needle,
                                 &needle_length) != 0)
        return 0;
    /* The legacy FlatValue evaluator uses C-string operations for these
     * predicates, so preserve its first-NUL boundary even though FLJ1 keeps
     * the full byte length for equality and direct access. */
    {
        const char *nul = (const char *)memchr(bytes, 0, length);
        if (nul) length = (size_t)(nul - bytes);
    }
    if (node->k == JN_STARTS)
        return length >= needle_length &&
               (!needle_length || memcmp(bytes, needle, needle_length) == 0);
    if (node->k == JN_ENDS)
        return length >= needle_length &&
               (!needle_length || memcmp(bytes + length - needle_length,
                                         needle, needle_length) == 0);
    if (needle_length > length) return 0;
    for (i = 0; i <= length - needle_length; ++i)
        if (!needle_length || memcmp(bytes + i, needle, needle_length) == 0)
            return 1;
    return 0;
}

static int jq_binary_eval(const JqAst *ast, int id,
                          const FlatJsonBinaryValue *root,
                          const FlatStringPool *literal_pool,
                          const JqContext *wildcard_context) {
    const JqNode *node = &ast->n[id];
    JqBinaryCandidate *values = NULL;
    int value_count = 0, i, j, hit = 0;
    if (node->k == JN_AND) {
        int left = jq_binary_eval(ast, node->a, root, literal_pool, wildcard_context);
        if (left <= 0) return left;
        return jq_binary_eval(ast, node->b, root, literal_pool, wildcard_context);
    }
    if (node->k == JN_OR) {
        int left = jq_binary_eval(ast, node->a, root, literal_pool, wildcard_context);
        if (left < 0 || left > 0) return left;
        return jq_binary_eval(ast, node->b, root, literal_pool, wildcard_context);
    }
    if (node->k == JN_NOT) {
        int result = jq_binary_eval(ast, node->a, root, literal_pool, wildcard_context);
        return result < 0 ? result : !result;
    }
    {
        int path_rc = jq_binary_path_values(root, &node->path, wildcard_context,
                                            &values, &value_count);
        if (path_rc < 0) return -1;
        if (path_rc > 0) return 0;
    }
    for (i = 0; i < value_count; ++i) {
        FlatJsonBinaryValue *value = &values[i].value;
        FlatJsonBinaryType type;
        int ok = 0;
        if (flat_json_binary_type(value, &type) != 0) { free(values); return -1; }
        switch (node->k) {
        case JN_EXISTS:
            ok = 1;
            break;
        case JN_CMP:
            if (!strcmp(node->op, "=")) {
                ok = jq_binary_equal_literal(value, &node->vals[0], literal_pool);
            } else if (!strcmp(node->op, "!=")) {
                ok = !jq_binary_equal_literal(value, &node->vals[0], literal_pool);
            } else if (type == FLAT_JSON_BINARY_NUMBER &&
                       node->vals[0].tag == VAL_NUMBER) {
                double left, right = flat_number_as_f64(&node->vals[0]);
                if (jq_binary_number(value, &left) == 0) {
                    if (!strcmp(node->op, ">")) ok = left > right;
                    else if (!strcmp(node->op, "<")) ok = left < right;
                    else if (!strcmp(node->op, ">=")) ok = left >= right;
                    else if (!strcmp(node->op, "<=")) ok = left <= right;
                }
            }
            break;
        case JN_BETWEEN:
            if (type == FLAT_JSON_BINARY_NUMBER) {
                double number;
                if (jq_binary_number(value, &number) == 0)
                    ok = number >= node->x && number <= node->y;
            }
            break;
        case JN_IS:
            if (!strcmp(node->word, "null"))
                ok = node->flag ? type != FLAT_JSON_BINARY_NULL :
                                  type == FLAT_JSON_BINARY_NULL;
            else if (!strcmp(node->word, "true") || !strcmp(node->word, "false")) {
                int boolean = 0;
                ok = type == FLAT_JSON_BINARY_BOOL &&
                     flat_json_binary_bool(value, &boolean) == 0 &&
                     boolean == (!strcmp(node->word, "true"));
            }
            break;
        case JN_LEN: {
            uint64_t length = 0;
            int have_length = 0;
            if (node->flag && type == FLAT_JSON_BINARY_ARRAY) {
                have_length = flat_json_binary_array_count(value, &length) == 0;
            } else if (!node->flag && type == FLAT_JSON_BINARY_STRING) {
                const char *string_bytes; size_t string_length;
                if (flat_json_binary_string(value, &string_bytes, &string_length) == 0) {
                    const char *nul = (const char *)memchr(string_bytes, 0, string_length);
                    if (nul) string_length = (size_t)(nul - string_bytes);
                    length = (uint64_t)string_length;
                    have_length = 1;
                }
            }
            if (have_length) {
                double expected = node->x;
                if (!strcmp(node->op, "=")) ok = (double)length == expected;
                else if (!strcmp(node->op, "!=")) ok = (double)length != expected;
                else if (!strcmp(node->op, ">")) ok = (double)length > expected;
                else if (!strcmp(node->op, "<")) ok = (double)length < expected;
                else if (!strcmp(node->op, ">=")) ok = (double)length >= expected;
                else if (!strcmp(node->op, "<=")) ok = (double)length <= expected;
            }
            break;
        }
        case JN_IN:
            for (j = 0; j < node->val_n; ++j)
                if (jq_binary_equal_literal(value, &node->vals[j], literal_pool)) {
                    ok = 1; break;
                }
            break;
        case JN_HAS:
            if (type == FLAT_JSON_BINARY_ARRAY) {
                uint64_t count, k;
                int found_all = 1, found_any = 0;
                if (flat_json_binary_array_count(value, &count) != 0) {
                    free(values); return -1;
                }
                for (j = 0; j < node->val_n; ++j) {
                    int found = 0;
                    for (k = 0; k < count; ++k) {
                        FlatJsonBinaryValue item;
                        if (flat_json_binary_array_get(value, k, &item) != 0) {
                            free(values); return -1;
                        }
                        if (jq_binary_equal_literal(&item, &node->vals[j], literal_pool)) {
                            found = 1; break;
                        }
                    }
                    if (found) found_any = 1;
                    else found_all = 0;
                }
                ok = node->flag ? found_all : found_any;
            }
            break;
        case JN_CONTAINS:
        case JN_STARTS:
        case JN_ENDS:
            if (type == FLAT_JSON_BINARY_STRING)
                ok = jq_binary_string_operator(value, node, literal_pool);
            break;
        case JN_TYPE:
            if (!strcasecmp(node->word, "number")) ok = type == FLAT_JSON_BINARY_NUMBER;
            else if (!strcasecmp(node->word, "string")) ok = type == FLAT_JSON_BINARY_STRING;
            else if (!strcasecmp(node->word, "bool") || !strcasecmp(node->word, "boolean"))
                ok = type == FLAT_JSON_BINARY_BOOL;
            else if (!strcasecmp(node->word, "null")) ok = type == FLAT_JSON_BINARY_NULL;
            else if (!strcasecmp(node->word, "list") || !strcasecmp(node->word, "array"))
                ok = type == FLAT_JSON_BINARY_ARRAY;
            else if (!strcasecmp(node->word, "object")) ok = type == FLAT_JSON_BINARY_OBJECT;
            break;
        default:
            break;
        }
        if (ok) { hit = 1; break; }
    }
    free(values);
    if (node->negate && (node->k == JN_IN || node->k == JN_HAS ||
                         node->k == JN_CONTAINS || node->k == JN_STARTS ||
                         node->k == JN_ENDS || node->k == JN_TYPE))
        return !hit;
    return hit;
}

int flat_json_query_match_binary(FlatNativeCtx *ctx, const void *plan,
                                 const void *bytes, size_t length, int *out_match) {
    FlatJsonBinaryDoc document;
    FlatJsonBinaryValue root;
    int matched;
    if (!ctx || !plan || (!bytes && length) || !out_match) return -2;
    *out_match = 0;
    if (flat_json_binary_open(&document, bytes, length) != 0) return 0;
    if (flat_json_binary_root(&document, &root) != 0) {
        flat_json_binary_close(&document);
        return 0;
    }
    matched = jq_binary_eval((const JqAst *)plan, ((const JqAst *)plan)->root,
                             &root, ctx->pool, NULL);
    flat_json_binary_close(&document);
    if (matched < 0) return -2;
    *out_match = matched;
    return 0;
}

void flat_json_query_free(void *plan) {
    free(plan);
}
