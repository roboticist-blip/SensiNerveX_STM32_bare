/*------------------------------------------------------------------------*/
/* Sample code of OS dependent functions for FatFs                        */
/* (C) ChaN, 2018      –  Stripped for SensiNerveX bare-metal             */
/*------------------------------------------------------------------------*/

#include "ff.h"

/* No OS – all mutex/semaphore functions are stubs */

#if FF_FS_REENTRANT
/* These are never called when FF_FS_REENTRANT=0 */
int ff_mutex_create(int vol)   { (void)vol; return 1; }
void ff_mutex_delete(int vol)  { (void)vol; }
int ff_mutex_take(int vol)     { (void)vol; return 1; }
void ff_mutex_give(int vol)    { (void)vol; }
#endif

/* Memory allocation – use static pool (no heap) */
/* FatFs only needs this for LFN when FF_USE_LFN==3, which we don't use */
void* ff_memalloc(UINT msize)  { (void)msize; return 0; }
void  ff_memfree(void* mblock) { (void)mblock; }
