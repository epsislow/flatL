#include "flat_dbmar_backend.h"
#include "flat_dbmar_runtime.h"

#if FLAT_WITH_DBMAR
static int n_open(void *s,const char*d,uint32_t*i,char*e,unsigned long z){return flat_dbmar_open(s,d,i,e,z);}
static int n_close(void*s,uint32_t i,char*e,unsigned long z){return flat_dbmar_close(s,i,e,z);}
static int n_exec(void*s,uint32_t i,const char*q,char*e,unsigned long z){return flat_dbmar_exec(s,i,q,e,z);}
static int n_prepare(void*s,uint32_t i,const char*q,uint32_t*t,char*e,unsigned long z){return flat_dbmar_prepare(s,i,q,t,e,z);}
static int n_bind(void*s,uint32_t i,int x,const FlatValue*v,const FlatStringPool*p,char*e,unsigned long z){return flat_dbmar_bind(s,i,x,v,p,e,z);}
static int n_step(void*s,uint32_t i,int*r,char*e,unsigned long z){return flat_dbmar_step(s,i,r,e,z);}
static int n_column(void*s,uint32_t i,int x,FlatValue*v,FlatStringPool*p,char*e,unsigned long z){return flat_dbmar_column(s,i,x,v,p,e,z);}
static int n_finalize(void*s,uint32_t i,char*e,unsigned long z){return flat_dbmar_finalize(s,i,e,z);}
static int n_column_count(void*s,uint32_t i,int*c,char*e,unsigned long z){return flat_dbmar_column_count(s,i,c,e,z);}
static int n_column_name(void*s,uint32_t i,int x,FlatValue*v,FlatStringPool*p,char*e,unsigned long z){return flat_dbmar_column_name(s,i,x,v,p,e,z);}
static int n_column_names(void*s,uint32_t i,FlatCollectionPool*c,FlatStringPool*p,FlatValue*v,char*e,unsigned long z){return flat_dbmar_column_names(s,i,c,p,v,e,z);}
static int n_row(void*s,uint32_t i,FlatCollectionPool*c,FlatStringPool*p,FlatValue*v,char*e,unsigned long z){return flat_dbmar_row(s,i,c,p,v,e,z);}
static int n_row_obj(void*s,uint32_t i,FlatCollectionPool*c,FlatStringPool*p,FlatValue*v,char*e,unsigned long z){return flat_dbmar_row_obj(s,i,c,p,v,e,z);}
static int n_affected(void*s,uint32_t i,unsigned long long*r,char*e,unsigned long z){return flat_dbmar_affected_rows(s,i,r,e,z);}
static int n_last_id(void*s,uint32_t i,unsigned long long*r,char*e,unsigned long z){return flat_dbmar_last_insert_id(s,i,r,e,z);}
static const FlatDbmarBackendOps native_ops={NULL,n_open,n_close,n_exec,n_prepare,n_bind,n_step,n_column,n_finalize,n_column_count,n_column_name,n_column_names,n_row,n_row_obj,n_affected,n_last_id};
void flat_dbmar_backend_native_init(FlatDbmarBackend*b,FlatDbmarRuntime*r){if(b){b->ops=&native_ops;b->state=r;}}
#endif
