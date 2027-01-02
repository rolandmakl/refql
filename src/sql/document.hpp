#ifndef REFQL_SQL_DOCUMENT_H
#define REFQL_SQL_DOCUMENT_H

#include <refql/metadata.hpp>
#include "identifier.hpp"

namespace refql::sql {

inline std::string document_check(const column_metadata& column)
{
    auto name = quote_identifier(column.name);
    bool binary = column.document == document_storage::binary;
    return name + " IS NULL OR (typeof(" + name +
           (binary ? ") = 'blob' AND json_valid(" : ") = 'text' AND json_valid(") +
           name + (binary ? ",8))" : "))");
}

// Bind JSON as text. Convert only at the SQLite storage boundary so
// updates and predicates can keep working on the engine's binary value.
inline void document_parameter(builder& out, char prefix, std::size_t slot, document_storage storage,
                               bool anonymous = false)
{
    if (prefix == '?' && storage != document_storage::none) {
        if (storage == document_storage::binary) out.append("jsonb(");
        out.append("CASE WHEN ").parameter(prefix, slot).append(" IS NULL OR json_valid(")
           .parameter(prefix, slot).append(") THEN ").parameter(prefix, slot).append(" ELSE json('') END");
        if (storage == document_storage::binary) out.append(")");
    } else if (anonymous && prefix == '?') out.append("?");
    else out.parameter(prefix, slot);
}

inline void document_output(builder& out, char prefix, document_storage storage, auto field)
{
    if (prefix != '?' || storage == document_storage::none) return field();
    bool binary = storage == document_storage::binary;
    out.append("CASE WHEN ");
    field();
    out.append(" IS NULL THEN NULL WHEN typeof(");
    field();
    out.append(binary ? ")='blob' AND json_valid(" : ")='text' AND json_valid(");
    field();
    out.append(binary ? ",8) THEN json(" : ") THEN (");
    field();
    out.append(") ELSE json('') END");
}

} // namespace refql::sql

#endif // REFQL_SQL_DOCUMENT_H
