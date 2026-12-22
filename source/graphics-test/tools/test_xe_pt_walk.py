#!/usr/bin/env python3
"""The page-table walker of the xe port (xkpi/override/xe/nmx_xe_pt_walk.c), compiled and run on the host.
A three-level tree is walked with callbacks that create children on demand (the bind side) and with callbacks that
only count (the unbind side). Contract under test: the callback gets a copy of the child pointer and the walk descends
into what the callback hands back; pt_post_descend runs once for each entry the walk descended into and never for an
empty entry or a level-0 table. The source is taken from a git revision (default: the working tree); a revision that
calls pt_post_descend for entries it did not descend into must FAIL (negative control).
  usage: test_xe_pt_walk.py [rev]
"""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
rev = sys.argv[1] if len(sys.argv) > 1 else None


def show(path):
    if rev:
        return subprocess.run(["git", "-C", str(ROOT), "show", f"{rev}:{path}"], capture_output=True, text=True, check=True).stdout
    return (ROOT / path).read_text()


TEST = r'''
#include <stdio.h>
#include <stdlib.h>
#include "xe_pt_walk.h"

static const u64 shifts[] = { 12, 21, 30 };      /* 4K pages, 2M and 1G directories */
static int entries, descents, posts, posts_without_child, creations;

static struct xe_ptw *node(void)
{
	struct xe_ptw *n = calloc(1, sizeof(*n));
	n->children = calloc(512, sizeof(void *));
	n->staging = calloc(512, sizeof(void *));
	return n;
}

/* bind side: create a child for an empty directory entry, record it in the parent's staged table, hand it back */
static int bind_entry(struct xe_ptw *parent, pgoff_t offset, unsigned int level, u64 addr, u64 next,
		      struct xe_ptw **child, enum page_walk_action *action, struct xe_pt_walk *walk)
{
	entries++;
	if (level > 0 && *child == NULL) {
		*child = node();
		parent->staging[offset] = *child;
		creations++;
	}
	return 0;
}

static int post(struct xe_ptw *parent, pgoff_t offset, unsigned int level, u64 addr, u64 next,
		struct xe_ptw **child, enum page_walk_action *action, struct xe_pt_walk *walk)
{
	posts++;
	if (*child == NULL || level == 0)
		posts_without_child++;
	return 0;
}

/* unbind side: look only */
static int look_entry(struct xe_ptw *parent, pgoff_t offset, unsigned int level, u64 addr, u64 next,
		      struct xe_ptw **child, enum page_walk_action *action, struct xe_pt_walk *walk)
{
	entries++;
	if (*child != NULL)
		descents++;
	return 0;
}

int main(void)
{
	struct xe_pt_walk_ops bind = { bind_entry, post }, look = { look_entry, post };
	struct xe_pt_walk w = { &bind, shifts, 2, false, true };
	struct xe_ptw *root = node();

	/* 1: a bind over 4 MiB creates two level-1 directories under one level-2 entry, then walks into them */
	int err = xe_pt_walk_range(root, 2, 0, 4 << 20, &w);
	printf("bind_err=%d created=%d visited=%d posts=%d\n", err, creations, entries, posts);
	printf("posts_without_child=%d\n", posts_without_child);

	/* 2: an unbind-style walk over a range nothing was bound in: post_descend must not run at all */
	entries = descents = posts = posts_without_child = 0;
	w.ops = &look;
	w.staging = false;			/* live tables: empty */
	err = xe_pt_walk_range(root, 2, 0, 4 << 20, &w);
	printf("look_err=%d posts_on_empty=%d\n", err, posts);

	/* 3: the same walk over the staged tables: post runs once for each entry descended into, all with a child */
	entries = descents = posts = posts_without_child = 0;
	w.staging = true;
	err = xe_pt_walk_range(root, 2, 0, 4 << 20, &w);
	printf("staged_descents=%d staged_posts=%d staged_posts_without_child=%d\n", descents, posts, posts_without_child);

	/* 4: the shared-table walk calls the root's entry callback once and finishes it with post_descend */
	entries = posts = 0;
	err = xe_pt_walk_shared(root, 2, 4096, (4 << 20) - 4096, &w);
	printf("shared_err=%d shared_entries_ge1=%d\n", err, entries >= 1);
	return 0;
}
'''

bad = 0


def check(name, ok):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name)


with tempfile.TemporaryDirectory() as td:
    d = pathlib.Path(td)
    (d / "linux").mkdir()
    (d / "linux/types.h").write_text("#include <stdint.h>\n#include <stddef.h>\n#include <stdbool.h>\ntypedef uint64_t u64;\ntypedef unsigned long pgoff_t;\n")
    (d / "xe_pt_walk.h").write_text(show("xkpi/override/xe/xe_pt_walk.h"))
    (d / "w.c").write_text(show("xkpi/override/xe/nmx_xe_pt_walk.c"))
    (d / "t.c").write_text(TEST)
    r = subprocess.run(["cc", "-w", "-I", str(d), "-o", str(d / "t"), str(d / "t.c"), str(d / "w.c")], capture_output=True, text=True)
    if r.returncode:
        print("FAIL could not compile:\n" + r.stderr[:1200]); sys.exit(1)
    out = dict(kv.split("=") for kv in subprocess.run([str(d / "t")], capture_output=True, text=True).stdout.split())
    check("a bind walk creates the missing directories and walks into them", out["created"] == "3" and out["bind_err"] == "0")
    check("the bind walk finishes each directory it descended into exactly once", out["posts"] == "3")
    check("post_descend is never called for an entry with no child or for a level-0 table", out["posts_without_child"] == "0")
    check("a walk over empty live tables never calls post_descend", out["posts_on_empty"] == "0" and out["look_err"] == "0")
    check("a walk over the staged tables descends into and finishes the same three directories",
          out["staged_descents"] == "3" and out["staged_posts"] == "3" and out["staged_posts_without_child"] == "0")
    check("the shared-table walk visits the root", out["shared_err"] == "0" and out["shared_entries_ge1"] == "1")
print("PASS" if not bad else f"{bad} FAILED")
sys.exit(1 if bad else 0)
