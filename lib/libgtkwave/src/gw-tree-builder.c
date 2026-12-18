#include "gw-tree-builder.h"

typedef struct
{
    GHashTable *children_by_name; /* owned gchar* -> unowned GwTreeNode* */
    GwTreeNode *last_child;
} ScopeIndex;

static void scope_index_free(gpointer data)
{
    ScopeIndex *idx = data;
    g_hash_table_destroy(idx->children_by_name);
    g_free(idx);
}

struct _GwTreeBuilder
{
    GObject parent_instance;

    GwTreeNode *root;
    GPtrArray *scopes;
    GArray *prefix_lens;
    GHashTable *scope_indices; /* unowned GwTreeNode* -> owned ScopeIndex* */

    GString *name_prefix;
    gchar hierarchy_delimiter;
    gchar hierarchy_delimiter_str[2];
};

G_DEFINE_TYPE(GwTreeBuilder, gw_tree_builder, G_TYPE_OBJECT)

enum
{
    PROP_HIERARCHY_DELIMITER = 1,
    N_PROPERTIES,
};

static GParamSpec *properties[N_PROPERTIES];

static void gw_tree_builder_finalize(GObject *object)
{
    GwTreeBuilder *self = GW_TREE_BUILDER(object);

    g_hash_table_destroy(self->scope_indices);
    g_array_free(self->prefix_lens, TRUE);
    g_ptr_array_free(self->scopes, TRUE);
    g_string_free(self->name_prefix, TRUE);
    gw_tree_node_free(self->root);

    G_OBJECT_CLASS(gw_tree_builder_parent_class)->finalize(object);
}

static void gw_tree_builder_set_property(GObject *object,
                                         guint property_id,
                                         const GValue *value,
                                         GParamSpec *pspec)
{
    GwTreeBuilder *self = GW_TREE_BUILDER(object);

    switch (property_id) {
        case PROP_HIERARCHY_DELIMITER:
            self->hierarchy_delimiter = g_value_get_uchar(value);
            self->hierarchy_delimiter_str[0] = self->hierarchy_delimiter;
            break;

        default:
            G_OBJECT_WARN_INVALID_PROPERTY_ID(object, property_id, pspec);
            break;
    }
}

static void gw_tree_builder_class_init(GwTreeBuilderClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);

    object_class->finalize = gw_tree_builder_finalize;
    object_class->set_property = gw_tree_builder_set_property;

    // TODO: use unichar property
    properties[PROP_HIERARCHY_DELIMITER] =
        g_param_spec_uchar("hierarchy-delimiter",
                           NULL,
                           NULL,
                           1,
                           127,
                           '.',
                           G_PARAM_CONSTRUCT_ONLY | G_PARAM_WRITABLE | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES, properties);
}

static void gw_tree_builder_init(GwTreeBuilder *self)
{
    self->root = gw_tree_node_new(GW_TREE_KIND_UNKNOWN, "root");

    self->scopes = g_ptr_array_new();
    g_ptr_array_add(self->scopes, self->root);

    self->prefix_lens = g_array_new(FALSE, FALSE, sizeof(gsize));
    self->scope_indices = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, scope_index_free);

    self->name_prefix = g_string_new(NULL);
}

GwTreeBuilder *gw_tree_builder_new(gchar hierarchy_delimiter)
{
    return g_object_new(GW_TYPE_TREE_BUILDER, "hierarchy-delimiter", hierarchy_delimiter, NULL);
}

GwTreeNode *gw_tree_builder_push_scope(GwTreeBuilder *self, GwTreeKind kind, const gchar *name)
{
    g_return_val_if_fail(GW_IS_TREE_BUILDER(self), NULL);
    g_return_val_if_fail(name != NULL && name[0] != '\0', NULL);

    GwTreeNode *parent = g_ptr_array_index(self->scopes, self->scopes->len - 1);
    GwTreeNode *scope = NULL;

    ScopeIndex *idx = g_hash_table_lookup(self->scope_indices, parent);
    if (idx == NULL) {
        idx = g_new0(ScopeIndex, 1);
        idx->children_by_name = g_hash_table_new(g_str_hash, g_str_equal);
        g_hash_table_insert(self->scope_indices, parent, idx);
    }

    scope = g_hash_table_lookup(idx->children_by_name, name);
    if (scope == NULL) {
        scope = gw_tree_node_new(kind, name);
        if (parent->child == NULL) {
            parent->child = scope;
        } else {
            idx->last_child->next = scope;
        }
        idx->last_child = scope;
        g_hash_table_insert(idx->children_by_name, scope->name, scope);
    }

    gsize prev_len = self->name_prefix->len;
    g_array_append_val(self->prefix_lens, prev_len);
    if (prev_len > 0) {
        g_string_append_c(self->name_prefix, self->hierarchy_delimiter);
    }
    g_string_append(self->name_prefix, scope->name);

    g_ptr_array_add(self->scopes, scope);

    return scope;
}

void gw_tree_builder_pop_scope(GwTreeBuilder *self)
{
    g_return_if_fail(GW_IS_TREE_BUILDER(self));

    // Don't pop the root scope
    if (self->scopes->len > 1) {
        g_ptr_array_set_size(self->scopes, self->scopes->len - 1);
        gsize prev_len = g_array_index(self->prefix_lens, gsize, self->prefix_lens->len - 1);
        g_array_set_size(self->prefix_lens, self->prefix_lens->len - 1);
        g_string_truncate(self->name_prefix, prev_len);
    }
}

const gchar *gw_tree_builder_get_name_prefix(GwTreeBuilder *self)
{
    g_return_val_if_fail(GW_IS_TREE_BUILDER(self), NULL);

    if (self->name_prefix->len > 0) {
        return self->name_prefix->str;
    } else {
        return NULL;
    }
}

static gchar *gw_tree_builder_get_symbol_name_common(GwTreeBuilder *self,
                                                     const gchar *identifier,
                                                     gint num_inidices,
                                                     gint index1,
                                                     gint index2)
{
    // This function temporarily adds the symbol name to the name prefix to
    // prevent additional allocations. After the string is copied into a new
    // buffer the original prefix string is restored by truncating it.
    guint prefix_len = self->name_prefix->len;

    if (self->name_prefix->len > 0) {
        g_string_append_c(self->name_prefix, self->hierarchy_delimiter);
    }
    g_string_append(self->name_prefix, identifier);

    if (num_inidices == 0) {
        // Nothing
    } else if (num_inidices == 1) {
        g_string_append_printf(self->name_prefix, "[%d]", index1);
    } else if (num_inidices == 2) {
        g_string_append_printf(self->name_prefix, "[%d:%d]", index1, index2);
    } else {
        g_return_val_if_reached(NULL);
    }

    gchar *ret = g_malloc(self->name_prefix->len + 1);
    memcpy(ret, self->name_prefix->str, self->name_prefix->len + 1);

    g_string_truncate(self->name_prefix, prefix_len);

    return ret;
}

// TODO: check how much better the performance is with the original implementation below
#if 0
/*
 * fast itoa for decimal numbers
 */
static char *itoa_2(int value, char *result)
{
    char *ptr = result, *ptr1 = result, tmp_char;
    int tmp_value;

    do {
        tmp_value = value;
        value /= 10;
        *ptr++ = "9876543210123456789"[9 + (tmp_value - value * 10)];
    } while (value);

    if (tmp_value < 0)
        *ptr++ = '-';
    result = ptr;
    *ptr-- = '\0';
    while (ptr1 < ptr) {
        tmp_char = *ptr;
        *ptr-- = *ptr1;
        *ptr1++ = tmp_char;
    }
    return (result);
}

/*
 * preformatted sprintf statements which remove parsing latency
 */
static int sprintf_2_sd(char *s, char *c, int d)
{
    char *s2 = s;

    while (*c) {
        *(s2++) = *(c++);
    }
    *(s2++) = '[';
    s2 = itoa_2(d, s2);
    *(s2++) = ']';
    *s2 = 0;

    return (s2 - s);
}

static int sprintf_2_sdd(char *s, char *c, int d, int d2)
{
    char *s2 = s;

    while (*c) {
        *(s2++) = *(c++);
    }
    *(s2++) = '[';
    s2 = itoa_2(d, s2);
    *(s2++) = ':';
    s2 = itoa_2(d2, s2);
    *(s2++) = ']';
    *s2 = 0;

    return (s2 - s);
}
#endif

gchar *gw_tree_builder_get_symbol_name(GwTreeBuilder *self, const gchar *identifier)
{
    g_return_val_if_fail(GW_IS_TREE_BUILDER(self), NULL);
    g_return_val_if_fail(identifier != NULL && identifier[0] != '\0', NULL);

    return gw_tree_builder_get_symbol_name_common(self, identifier, 0, 0, 0);
}

gchar *gw_tree_builder_get_symbol_name_with_one_index(GwTreeBuilder *self,
                                                      const gchar *identifier,
                                                      gint index)
{
    g_return_val_if_fail(GW_IS_TREE_BUILDER(self), NULL);
    g_return_val_if_fail(identifier != NULL && identifier[0] != '\0', NULL);

    return gw_tree_builder_get_symbol_name_common(self, identifier, 1, index, 0);
}

gchar *gw_tree_builder_get_symbol_name_with_two_indices(GwTreeBuilder *self,
                                                        const gchar *identifier,
                                                        gint index1,
                                                        gint index2)
{
    g_return_val_if_fail(GW_IS_TREE_BUILDER(self), NULL);
    g_return_val_if_fail(identifier != NULL && identifier[0] != '\0', NULL);

    return gw_tree_builder_get_symbol_name_common(self, identifier, 2, index1, index2);
}

GwTreeNode *gw_tree_builder_build(GwTreeBuilder *self)
{
    g_return_val_if_fail(GW_IS_TREE_BUILDER(self), NULL);
    g_return_val_if_fail(self->scopes->len > 0, NULL);

    g_hash_table_remove_all(self->scope_indices);

    GwTreeNode *root = g_ptr_array_index(self->scopes, 0);
    return g_steal_pointer(&root->child);
}

GwTreeNode *gw_tree_builder_get_current_scope(GwTreeBuilder *self)
{
    g_return_val_if_fail(GW_IS_TREE_BUILDER(self), NULL);

    // Return NULL instead of the root scope
    if (self->scopes->len <= 1) {
        return NULL;
    }

    return g_ptr_array_index(self->scopes, self->scopes->len - 1);
}