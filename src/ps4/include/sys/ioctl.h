/* ioctl(2), the one call the save work needs: /dev/sbl_srv takes the sealed
   key through it. FreeBSD's ioctl is variadic; every call here passes exactly
   one pointer, which is all the SBL commands take. */
#ifndef VAF_SYS_IOCTL_H
#define VAF_SYS_IOCTL_H

int ioctl(int fd, unsigned long request, void *arg);

#endif
