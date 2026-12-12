/*
 * TX/OS - error.h
 * Error values shared by the kernel, filesystem and executable API.
 *
 * Success is zero.  Errors are negative so an "int bytes transferred"
 * return value can carry either a count or an error.  This is not meant to
 * emulate POSIX errno; the names are TX/OS names and the strings are
 * phrased in the style of a DOS message.
 */
#ifndef TXOS_ERROR_H
#define TXOS_ERROR_H

#include "types.h"

enum tx_error {
    TX_OK             =   0,
    TX_ERR_IO         =  -1,
    TX_ERR_NOMEM      =  -2,
    TX_ERR_INVAL      =  -3,
    TX_ERR_NOENT      =  -4,
    TX_ERR_EXIST      =  -5,
    TX_ERR_NOTDIR     =  -6,
    TX_ERR_ISDIR      =  -7,
    TX_ERR_FULL       =  -8,
    TX_ERR_NOTEMPTY   =  -9,
    TX_ERR_UNSUPPORTED= -10,
    TX_ERR_BUSY       = -11,
    TX_ERR_PERM       = -12,
    TX_ERR_NODEV      = -13,
    TX_ERR_NOFS       = -14,
    TX_ERR_BADFS      = -15,
    TX_ERR_RANGE      = -16,
    TX_ERR_TIMEOUT    = -17,
    TX_ERR_CANCEL     = -18,
    TX_ERR_NAMETOOLONG= -19,
    TX_ERR_BADNAME    = -20,
    TX_ERR_EOF        = -21,
    TX_ERR_UNKNOWN    = -22
};

typedef int tx_status_t;

/* Human-readable CP437/ASCII error text, without trailing punctuation. */
const char *tx_strerror(tx_status_t err);

/* Convenience: nonzero means success. */
static inline bool tx_ok(tx_status_t s) { return s == TX_OK; }

#endif /* TXOS_ERROR_H */
