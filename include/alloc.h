/*
  OMPi OpenMP Compiler
  == Copyright (C) 2001, 2003, 2004, 2007 the OMPi Team
  == Department of Computer Science, University of Ioannina

  This file is part of OMPi.

  OMPi is free software; you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation; either version 2 of the License, or
  (at your option) any later version.

  OMPi is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with OMPi; if not, write to the Free Software
  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
*/

/*! \file allow.h
    \brief Memory allocation
 */

#ifndef __ALLOC_H__
#define __ALLOC_H__

#include "ps_config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* borrowed and adapted from OMPi's lib/ort.c */
static inline void *_ort_calloc(size_t size)
{
	void *ptr = calloc(1, size);

	if (ptr == NULL) {
		fprintf(stderr, "[PSTHREADS] memory allocation failed\n");
		exit(EXIT_FAILURE);
	}

	return ptr;
}

static inline void *_ort_calloc_aligned_ex(size_t size, size_t alignment, void **actual)
{
	void *ptr = NULL;
	int rc;

	rc = posix_memalign(&ptr, alignment, size);

	if (rc != 0) {
		fprintf(stderr,"[PSTHREADS] aligned allocation failed: %s\n", strerror(rc));
		exit(EXIT_FAILURE);
	}

	memset(ptr, 0, size);

	if (actual != NULL)
		*actual = ptr;

	return ptr;
}

static inline void *_ort_calloc_aligned(size_t size, void **actual)
{
	return _ort_calloc_aligned_ex(size, CACHE_LINE_SIZE, actual);
}




#endif
