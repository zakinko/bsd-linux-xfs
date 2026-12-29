/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
 */

/*
 * Access control lists, as Linux leaves them in extended attributes.  XFS does
 * not look into them, so what has to happen to them when a file is made or
 * its mode changes is done here.
 */

#include <sys/cdefs.h>

#include "nb_node.h"

#include <sys/kmem.h>
#include <sys/malloc.h>
#include <sys/stat.h>

#define NB_ACE_SIZE	(ACL_MAX_ENTRIES * sizeof(struct nb_ace))

static struct acl *
nb_acl_import(const struct nb_ace *ace, unsigned int count)
{
	struct acl *acl = acl_alloc(M_WAITOK | M_ZERO);
	unsigned int i;

	acl->acl_maxcnt = ACL_MAX_ENTRIES;
	acl->acl_cnt = count;
	for (i = 0; i < count; i++) {
		acl->acl_entry[i].ae_tag = ace[i].tag;
		acl->acl_entry[i].ae_perm = ace[i].perm;
		acl->acl_entry[i].ae_id =
		    ace[i].tag == ACL_USER || ace[i].tag == ACL_GROUP ?
		    ace[i].id : ACL_UNDEFINED_ID;
	}
	return acl;
}

/* *aclp becomes NULL if there is no list. */
static int
nb_acl_read(struct inode *ip, bool dflt, struct acl **aclp)
{
	struct nb_ace *ace;
	struct acl *acl;
	unsigned int count;
	int error;

	*aclp = NULL;
	ace = kmem_alloc(NB_ACE_SIZE, KM_SLEEP);
	error = nb_inode_acl(ip, dflt, ace, ACL_MAX_ENTRIES, &count);
	if (error || count == 0)
		goto out;
	acl = nb_acl_import(ace, count);
	error = acl_posix1e_check(acl);
	if (error)
		acl_free(acl);
	else
		*aclp = acl;
out:
	kmem_free(ace, NB_ACE_SIZE);
	return error;
}

static int
nb_acl_write(struct inode *ip, bool dflt, const struct acl *acl)
{
	struct nb_ace *ace;
	unsigned int i;
	int error;

	ace = kmem_alloc(NB_ACE_SIZE, KM_SLEEP);
	for (i = 0; i < acl->acl_cnt; i++) {
		ace[i].tag = acl->acl_entry[i].ae_tag;
		ace[i].id = acl->acl_entry[i].ae_id;
		ace[i].perm = acl->acl_entry[i].ae_perm;
	}
	error = nb_inode_set_acl(ip, dflt, ace, acl->acl_cnt);
	kmem_free(ace, NB_ACE_SIZE);
	return error;
}

/*
 * A file whose list cannot be read or does not make sense is nobody's but the
 * superuser's: mode bits alone would let in people whom the list keeps out.
 */
int
nb_acl_get(struct nb_node *n, struct acl **aclp)
{
	int error = 0;

	mutex_enter(&n->acllock);
	if (!n->aclknown) {
		error = nb_acl_read(n->ip, false, &n->acl);
		n->aclknown = error == 0;
	}
	*aclp = n->acl;
	mutex_exit(&n->acllock);
	return error;
}

/* The vnode is locked exclusively, so nobody looks at the list. */
void
nb_acl_forget(struct nb_node *n)
{

	mutex_enter(&n->acllock);
	if (n->acl != NULL)
		acl_free(n->acl);
	n->acl = NULL;
	n->aclknown = false;
	mutex_exit(&n->acllock);
}

/*
 * The mode shows the entries of the owner and of others, and in place of the
 * group's the mask if there is one.  Changing one changes the other.
 */
static void
nb_acl_set_mode(struct acl *acl, mode_t mode)
{
	struct acl_entry *group = NULL, *mask = NULL;
	unsigned int i;

	for (i = 0; i < acl->acl_cnt; i++) {
		switch (acl->acl_entry[i].ae_tag) {
		case ACL_USER_OBJ:
		case ACL_OTHER:
			acl->acl_entry[i].ae_perm = acl_posix1e_mode_to_perm(
			    acl->acl_entry[i].ae_tag, mode);
			break;
		case ACL_GROUP_OBJ:
			group = &acl->acl_entry[i];
			break;
		case ACL_MASK:
			mask = &acl->acl_entry[i];
			break;
		}
	}
	if (mask == NULL)
		mask = group;
	if (mask != NULL)
		mask->ae_perm = acl_posix1e_mode_to_perm(ACL_GROUP_OBJ, mode);
}

/* The mode has changed. */
int
nb_acl_chmod(struct nb_node *n, mode_t mode)
{
	struct acl *acl;
	int error;

	error = nb_acl_get(n, &acl);
	if (error || acl == NULL)
		return error;
	nb_acl_set_mode(acl, mode);
	error = nb_acl_write(n->ip, false, acl);
	nb_acl_forget(n);
	return error;
}

/*
 * What a new file gets from the directory: *aclp is the directory's default
 * list, or NULL if it has none.  *mode is limited by it.
 */
int
nb_acl_inherit(struct inode *dir, mode_t *mode, struct acl **aclp)
{
	int error;

	error = nb_acl_read(dir, true, aclp);
	if (error == 0 && *aclp != NULL)
		*mode = (*mode & S_IFMT) |
		    acl_posix1e_newfilemode(*mode & ALLPERMS, *aclp);
	return error;
}

/* Takes acl from nb_acl_inherit() and gives it to the new file. */
int
nb_acl_give(struct inode *ip, mode_t mode, struct acl *acl)
{
	int error = 0;

	if (S_ISDIR(mode))
		error = nb_acl_write(ip, true, acl);
	nb_acl_set_mode(acl, mode);
	if (error == 0)
		error = nb_acl_write(ip, false, acl);
	acl_free(acl);
	return error;
}
