#include "flat_dbmar_backend.h"

int flat_dbmar_backend_valid(const FlatDbmarBackend *b) {
    return b && b->ops && b->state && b->ops->open && b->ops->close &&
           b->ops->exec && b->ops->prepare && b->ops->bind && b->ops->step &&
           b->ops->column && b->ops->finalize && b->ops->column_count &&
           b->ops->column_name && b->ops->column_names && b->ops->row &&
           b->ops->row_obj && b->ops->affected_rows && b->ops->last_insert_id;
}
