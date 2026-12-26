/*
 * TX/OS - kernel/lib/errors.c
 * DOS-flavoured user-facing error strings.
 */
#include "error.h"

const char *tx_strerror(tx_status_t err)
{
    switch (err) {
    case TX_OK:              return "Success";
    case TX_ERR_IO:          return "General I/O error";
    case TX_ERR_NOMEM:       return "Out of memory";
    case TX_ERR_INVAL:       return "Invalid parameter";
    case TX_ERR_NOENT:       return "File not found";
    case TX_ERR_EXIST:       return "File already exists";
    case TX_ERR_NOTDIR:      return "Path is not a directory";
    case TX_ERR_ISDIR:       return "Access denied - is a directory";
    case TX_ERR_FULL:        return "Insufficient disk space or table full";
    case TX_ERR_NOTEMPTY:    return "Directory not empty";
    case TX_ERR_UNSUPPORTED: return "Not supported";
    case TX_ERR_BUSY:        return "Device or file busy";
    case TX_ERR_PERM:        return "Access denied";
    case TX_ERR_NODEV:       return "Device not present";
    case TX_ERR_NOFS:        return "No filesystem on drive";
    case TX_ERR_BADFS:       return "Invalid filesystem";
    case TX_ERR_RANGE:       return "Value out of range";
    case TX_ERR_TIMEOUT:     return "Device timeout";
    case TX_ERR_CANCEL:      return "Cancelled by user";
    case TX_ERR_NAMETOOLONG: return "Path is too long";
    case TX_ERR_BADNAME:     return "Invalid file name";
    case TX_ERR_EOF:         return "End of file";
    default:                 return "Unknown error";
    }
}
