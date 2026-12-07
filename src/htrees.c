#include "htrees.h"
#include "stack.h"

#include <math.h>
#include <string.h>
#include <tinyexpr.h>
#include <stdlib.h>
#include <float.h>

/* NOTE from gawk API documentation:
 * All pointers filled in by gawk point to memory managed by gawk and should be treated by the extension as read-only.

Memory for all strings passed into gawk from the extension must come from calling one of gawk_malloc(), gawk_calloc(), or gawk_realloc(), and is managed by gawk from then on */

// HTrees, found by their name in a gawk program, are contained here
TREETYPE* trees = NULL;

// Stack of node queues (which are also STACK*)
STACK* current_iterators = NULL;

void free_htree(foint tree)
{
	HTreeFree((HTREE*)tree.v);
}

bool init_trees()
{
	// NOTE: 4 seems like a reasonable maximum (before the stack has to resize) of for-in loops going at once
	const int INITIAL_ITERATORS = 4;
	trees = TreeAlloc((pCmpFcn)strcmp, (pFointCopyFcn)strdup, (pFointFreeFcn)free, NULL, (pFointFreeFcn)free_htree);
	current_iterators = StackAlloc(INITIAL_ITERATORS);

	on_exit((void*)do_at_exit, NULL);
	return trees != NULL;
}

// NOTE: Ignoring "discards qualifiers" when it's only because it's being put into a foint;
// e.g. TreeInsert creates a copy of the string/key, so the char* in foint may as well be const char*
HTREE* create_tree(const char* name, const int depth)
{
	HTREE* array = HTreeAlloc(depth, (pCmpFcn)strcmp, (pFointCopyFcn)strdup, (pFointFreeFcn)free, (pFointCopyFcn)strdup, (pFointFreeFcn)free);
	TreeInsert(trees, (foint){.s=name}, (foint){.v=array});

	return array;
}

void delete_tree(const char* name)
{
	TreeDelete(trees, (foint){.s=name});
}

const double tree_length(const char* name)
{
	foint htree;

	if (TreeLookup(trees, (foint){.s=name}, &htree))
	{
		return ((HTREE*)htree.v)->n;
	}
	else
	{
		return strlen(name);
	}
}

static void fill_foints(const char** strs, foint* result, const unsigned char count)
{
	for (unsigned char i = 0; i < count; ++i)
	{
		result[i].s = strs[i];
	}
}

void tree_insert(const char* tree, const char** subscripts, const foint value, const unsigned char depth)
{
	foint htree;
	
	if (TreeLookup(trees, (foint){.s=tree}, &htree))
	{
		foint keys[depth];
		fill_foints(subscripts, keys, depth);
		HTreeInsert(htree.v, keys, value);
	}
	else
	{
		foint keys[depth];
		fill_foints(subscripts, keys, depth);
		htree.v = create_tree(tree, depth);
		HTreeInsert(htree.v, keys, value);
	}
}

static foint* get_element(const char* tree, const char** subscripts, const unsigned char depth)
{
	foint _htree;
	foint keys[depth];
	fill_foints(subscripts, keys, depth);
	foint* result;

	if (TreeLookup(trees, (foint){.s=tree}, &_htree))
	{
		HTREE* htree = _htree.v;

		if (depth != htree->depth)
		{
			fatal(ext_id, "Incorrect number of subscripts given for tree depth; treating array as a scalar value");
		}

		result = UnsafeHTreeLookDel(htree, keys, depth, false);
		
		if (result == NULL)
		{
			result = UnsafeHTreeInsert(htree, keys, (foint){.s=""});
		}
	}
	else
	{
		HTREE* htree = create_tree(tree, depth);
		result = UnsafeHTreeInsert(htree, keys, (foint){.s=""});
	}

	return result;
}

const char* query_tree(const char* tree, const char** subscripts, const unsigned char depth)
{
	return get_element(tree, subscripts, depth)->s;
}

static char* remove_trailing_zeroes(char* num)
{
	unsigned char first_last_zero_idx = 0;
	const char* from_point = strchr(num, '.');
	
	for (unsigned char i = strlen(from_point)-1; i > 0; --i)
	{
		if (from_point[i] == '0') first_last_zero_idx = i;
		else break;
	}

	unsigned char end_pos;
	if (first_last_zero_idx == 1)
		end_pos = from_point - num;
	else
	 	end_pos = from_point + first_last_zero_idx - num;
	num[end_pos] = '\0';
		
	return realloc(num, (end_pos + 1) * sizeof(char));
}

const double tree_modify(const char* tree, const char** subscripts, const unsigned char depth, const char* expr)
{
	foint* result = get_element(tree, subscripts, depth);
	double x = atof(result->s);
	
	te_variable vars[] = { {"x", &x} };
	int err;
	char* _expr = malloc((strlen(result->s) + strlen(expr) + 1) * sizeof(char));
	strcpy(_expr, result->s);
	strcat(_expr, expr);
	te_expr* te = te_compile(_expr, vars, 1, &err);

	if (te != NULL)
	{
		x = te_eval(te);
		te_free(te);
		free(_expr);

		result->s = realloc(result->s, DBL_DECIMAL_DIG * sizeof(char));
		sprintf(result->s, "%f", x);
		result->s = remove_trailing_zeroes(result->s);

		return x;
	}
	else
		fatal(ext_id, "tree_modify: Invalid expression given; parse error");
}

// NOTE: mult is always -1 or 1
const double increment(const char* tree, const char** args, const unsigned char argc, const char mult)
{
	foint _htree;
	double amount = 1;
	unsigned char amount_digits = 1;
	foint* result;

	if (TreeLookup(trees, (foint){.s=tree}, &_htree))
	{
		HTREE* htree = _htree.v;
		unsigned char depth;

		if (argc == htree->depth)
			depth = argc;
		else
		{
			amount = atof(args[argc-1]);
			amount_digits = strlen(args[argc-1]);
			depth = argc-1;
		}

		foint keys[depth];
		fill_foints(args, keys, depth);

		if (depth != htree->depth)
		{
			fatal(ext_id, "tree_increment: Incorrect number of subscripts given for tree depth; treating array as a scalar value");
		}

		result = UnsafeHTreeLookDel(htree, keys, depth, false);
		
		if (result == NULL)
		{
			result = UnsafeHTreeInsert(htree, keys, (foint){.s="0"});
		}
	}
	else
	{
		amount = atof(args[argc-1]);
		amount_digits = strlen(args[argc-1]);
		unsigned char depth = argc-1;

		if (amount == 0)
		{
			amount = 1;
			amount_digits = 1;
			depth = argc;
		}

		foint keys[depth];
		fill_foints(args, keys, depth);
		HTREE* htree = create_tree(tree, depth);
		result = UnsafeHTreeInsert(htree, keys, (foint){.s="0"});
	}

	double num = atof(result->s);
	unsigned int len = (num == 0 ? 1 : strlen(result->s)) + amount_digits + 8;
	// + 8 = 1 for '.' and \0, 6 for default precision of %f
	num += amount * mult;
	result->s = realloc(result->s, len * sizeof(char));
	sprintf(result->s, "%f", num);
	result->s = remove_trailing_zeroes(result->s);

	return num;
}

const double tree_increment(const char* tree, const char** args, const unsigned char argc)
{
	return increment(tree, args, argc, 1);
}

const double tree_decrement(const char* tree, const char** args, const unsigned char argc)
{
	return increment(tree, args, argc, -1);
}

const bool tree_elem_exists(const char* tree, const char** subscripts, const unsigned char depth)
{
	foint htree;
	TreeLookup(trees, (foint){.s=tree}, &htree);
	foint _subscripts[depth];
	fill_foints(subscripts, _subscripts, depth);

	return UnsafeHTreeLookDel(htree.v, _subscripts, depth, false) != NULL;
}

void tree_remove(const char* tree, const char** subscripts, const unsigned char depth)
{
	foint htree;

	if (TreeLookup(trees, (foint){.s=tree}, &htree))
	{
		foint _subscripts[depth];
		fill_foints(subscripts, _subscripts, depth);
		UnsafeHTreeLookDel(htree.v, _subscripts, depth, true);
	}
}

const unsigned short is_tree(const char* tree, const char** subscripts, const unsigned char depth)
{
	foint _htree;

	if (!TreeLookup(trees, (foint){.s=tree}, &_htree))
		return 0;

	if (depth == 0)
		return true;

	HTREE* htree = _htree.v;
	foint _subscripts[depth];
	fill_foints(subscripts, _subscripts, depth);

	if (UnsafeHTreeLookDel(htree, _subscripts, depth, false) == NULL)
		return 0;

	return depth < htree->depth;
}

typedef struct _iterator
{
	unsigned int hash; // Needed to validate if a certain iterator already exists or not
	STACK* current;
} ITERATOR;

static const unsigned int hash_query(const char* tree, const char** subscripts, const unsigned char depth)
{
	const unsigned int M = 1e9 + 9;
	#define hash_step(c) result = (result + (c) * p_raised_i) % M; \
		p_raised_i = (p_raised_i * 67) % M;

	unsigned int result = 0;
	unsigned int p_raised_i = 1;

	for (unsigned int i = 0; i < strlen(tree); ++i)
	{
		hash_step(tree[i]);
	}

	for (unsigned int i = 0; i < depth; ++i)
	{
		hash_step(31); // Use some delimiter between subscripts to avoid duplicate hashes
		for (unsigned int j = 0; j < strlen(subscripts[i]); ++j)
		{
			hash_step(subscripts[i][j]);
		}
	}

	return result;
}

// Creates an iterator if one is not found for the given query, and the HTREE of that name has valid elements to create one
static STACK* get_iterator(const char* tree, const char** subscripts, const unsigned char depth, const bool force_create)
{
	foint _htree;

	if (!TreeLookup(trees, (foint){.s=tree}, &_htree))
		return NULL;

	HTREE* htree = _htree.v;
	const unsigned char htree_depth = htree->depth;
	
	if (depth == htree_depth)
	{
		fatal(ext_id, "Attempt to iterate through a scalar value");
	}

	ITERATOR* last;
	unsigned int hash = hash_query(tree, subscripts, depth);

	if (StackSize(current_iterators) == 0 || force_create ||
		hash != (last = StackTop(current_iterators).v)->hash)
	{
		if (htree->tree->root == NULL)
		{
			return NULL;
		}
		else
		{
			const int INITIAL_ITERATOR_SIZE = 4; // maximum size of the iterator = height of the tree
			ITERATOR* new = malloc(sizeof(ITERATOR));
			new->current = StackAlloc(INITIAL_ITERATOR_SIZE);
			new->hash = hash;
			foint result;

			if (depth == 0)
				result.v = htree->tree->root;
			else
			{
				foint _subscripts[depth];
				fill_foints(subscripts, _subscripts, depth);
				result = *UnsafeHTreeLookDel(htree, _subscripts, depth, false);
				result.v = ((TREETYPE*)result.v)->root;
			}

			StackPush(new->current, result);
			foint iterator = {.v=new};
			StackPush(current_iterators, iterator);

			return new->current;
		}
	}
	else
	{
		return last->current;
	}
}

static Boolean visit_next_node(STACK* iterator, foint* result)
{
	if (StackSize(iterator) == 0)
		return false;

	NODETYPE* current_node = StackPop(iterator).v;

	if (current_node->left != NULL)
		StackPush(iterator, (foint){.v=current_node->left});
#if TREE_USES_AVL
	if (getRight(current_node) != NULL)
		StackPush(iterator, (foint){.v=getRight(current_node)});
#else
	if (current_node->right != NULL)
		StackPush(iterator, (foint){.v=current_node->right});
#endif

	*result = current_node->key;
	return true;
}

// Returns the next index, not the next element
const char* tree_next(const char* tree, const char** subscripts, const unsigned char depth)
{
	foint result;
	STACK* node_queue = get_iterator(tree, subscripts, depth, false);

	if (node_queue != NULL)
	{
		if (visit_next_node(node_queue, &result))
		{
			return result.s;
		}
		else
		{
			fatal(ext_id, "get_tree_next: Attempt to infinitely iterate through the given tree");
		}
	}

	fatal(ext_id, "get_tree_next: No items in tree");
	return "";
}

static void iterators_pop()
{
	ITERATOR* item = StackPop(current_iterators).v;
	StackFree(item->current);
	free(item);
}

// NOTE: Might have to change to larger return type
const unsigned int tree_iters_remaining(const char* tree, const char** subscripts, const unsigned char depth)
{
	foint result;
	STACK* node_queue = get_iterator(tree, subscripts, depth, false);
	
	if (node_queue == NULL) // No elements found to iterate
		return 0;

	const int remaining = StackSize(node_queue);

	if (remaining == 0)
		iterators_pop();

	return remaining;
}

bool tree_iter_create(const char* tree, const char** subscripts, const unsigned char depth)
{
	// TODO: rename everything referencing queue?
	STACK* node_queue = get_iterator(tree, subscripts, depth, true);
	return node_queue != NULL;
}

void tree_iter_break()
{
	if (StackSize(current_iterators) == 0)
	{
		fatal(ext_id, "tree_iter_break: Cannot break if the corresponding iterator does not exist");
	}

	iterators_pop();
}

static foint copy_ptr(foint p) { return p; }

static unsigned int setup_asort(const char** source, const unsigned char sdepth, TREETYPE** stree, const char** dest, const unsigned char ddepth, TREETYPE** dtree)
{
	foint temp;
	HTREE* htree;

	if (!TreeLookup(trees, (foint){.s=source[0]}, &temp))
		return 0;
	htree = temp.v;
	if (sdepth != htree->depth)
		return 0;
	foint skeys[sdepth-1];
	fill_foints(&source[1], skeys, sdepth-1);
	foint* search = UnsafeHTreeLookDel(htree, skeys, sdepth-1, false);
	if (search == NULL) return 0;
	*stree = search->v;

	if (dest == NULL)
	{
		*dtree = *stree;
		return 1;
	}

	if (!TreeLookup(trees, (foint){.s=dest[0]}, &temp))
		temp.v = create_tree(dest[0], ddepth);
	htree = temp.v;
	if (ddepth != htree->depth)
		return 0;
	foint dkeys[ddepth];
	fill_foints(&dest[1], dkeys, ddepth-1);
	dkeys[ddepth-1].s = "1"; // key "1" used so it will certainly be replaced; we only need it to create the tree
	UnsafeHTreeLookDel(htree, dkeys, ddepth-1, true); // in order to clear the tree at dest, if it exists
	search = UnsafeHTreeInsert(htree, dkeys, (foint){.s=""});
	search = UnsafeHTreeLookDel(htree, dkeys, ddepth-1, false);
	*dtree = search->v;

	return 1;
}

typedef struct _asort_step
{
	foint* values;
	int i;
} ASORT_STEP;

static int asort_traverse(foint globals, foint key, foint data)
{
	ASORT_STEP* step = globals.v;
	step->values[step->i].s = strdup(data.s);
	step->i++;
	return 1;
}

static int asort_traverse_i(foint globals, foint key, foint data)
{
	ASORT_STEP* step = globals.v;
	step->values[step->i].s = strdup(key.s);
	step->i++;
	return 1;
}

static int asort_compare(const void* a, const void* b)
{
	const char* left = ((foint*)a)->s;
	const char* right = ((foint*)b)->s;
	return strcmp(left, right);
}

static int asort_clear(foint globals, foint key, foint data) { return -1; }

static const unsigned int asort_common(const char** source, const unsigned char sdepth, const char** dest, const unsigned char ddepth, const bool sort_indices)
{
	TREETYPE* stree;
	TREETYPE* dtree;
	unsigned int result = setup_asort(source, sdepth, &stree, dest, ddepth, &dtree);
	unsigned int n = stree->n;
	foint values[n];
	ASORT_STEP first = {values, 0};

	if (sort_indices) // populate values list
		TreeTraverse((foint){.v=&first}, stree, asort_traverse_i);
	else
		TreeTraverse((foint){.v=&first}, stree, asort_traverse);

	qsort(values, n, sizeof(foint), asort_compare);
	TreeTraverse((foint)0, dtree, asort_clear); // clear out destination tree; no effect if stree != dtree
	// TODO: custom comparator by checking against the standard strings you can supply to asort
	assert(dtree->n == 0);
	int buf_size = 1;

	for (int i = 1; i <= n;)
	{
		char buf[buf_size+1];
		foint key = {.s=buf};
		sprintf(key.s, "%i", i);
		TreeInsert(dtree, key, values[i-1]);
		free(values[i-1].s);
		if (++i % 10 == 0) buf_size++;
	}

	return n;
}

const unsigned int asort_tree(const char** source, const unsigned char sdepth, const char** dest, const unsigned char ddepth)
{
	return asort_common(source, sdepth, dest, ddepth, false);
}

const unsigned int asorti_tree(const char** source, const unsigned char sdepth, const char** dest, const unsigned char ddepth)
{
	return asort_common(source, sdepth, dest, ddepth, true);
}

void do_at_exit(void* data, int exit_status)
{
	while(StackSize(current_iterators) > 0)
		iterators_pop();

	TreeFree(trees);
	StackFree(current_iterators);
}
