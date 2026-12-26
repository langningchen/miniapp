// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// miniapp is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// miniapp is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with miniapp.  If not, see <https://www.gnu.org/licenses/>.

#include "Database.hpp"

DATABASE::DATABASE(const std::string &filePath)
{
    // 打开失败时必须把 conn 置空：老实现 close 之后忘了置空，
    // 后续 query() 的 ASSERT(conn != nullptr) 会通过，但 conn 是悬空指针，
    // 一调用就 segfault——设备上表现为「进页面整个进程重启」。
    conn = nullptr;
    if (sqlite3_open(filePath.c_str(), &conn) != SQLITE_OK)
    {
        if (conn)
            sqlite3_close(conn);
        conn = nullptr;
    }
}
DATABASE::~DATABASE()
{
    if (conn)
        sqlite3_close(conn);
}

std::vector<std::unordered_map<std::string, std::string>> DATABASE::query(const std::string &sql) const
{
    // 连接不可用时抛可捕获的异常，而不是让悬空指针走进 sqlite3。
    if (conn == nullptr)
        throw std::runtime_error("database connection is not open");
    ASSERT(!sql.empty());

    sqlite3_stmt *stmt = nullptr;
    ASSERT_DATABASE_OK(sqlite3_prepare_v2(conn, sql.c_str(), -1, &stmt, nullptr));

    std::vector<std::unordered_map<std::string, std::string>> rows;
    int columnCount = sqlite3_column_count(stmt);
    while (sqlite3_step(stmt) == SQLITE_ROW)
    {
        std::unordered_map<std::string, std::string> row;
        for (int i = 0; i < columnCount; ++i)
        {
            const unsigned char *value = sqlite3_column_text(stmt, i);
            row[sqlite3_column_name(stmt, i)] = value ? std::string(reinterpret_cast<const char *>(value)) : "";
        }
        rows.push_back(std::move(row));
    }
    ASSERT_DATABASE_OK(sqlite3_finalize(stmt));
    return rows;
}

void DATABASE::exec(const std::string &sql) const
{
    if (conn == nullptr)
        throw std::runtime_error("database connection is not open");
    ASSERT(!sql.empty());

    // PRAGMA/ALTER 迁移语句会返回结果集，用回调忽略即可。
    ASSERT_DATABASE_OK(sqlite3_exec(conn, sql.c_str(), nullptr, nullptr, nullptr));
}

TABLE DATABASE::table(const std::string &tableName) { return TABLE(conn, tableName); }
SELECT DATABASE::select(const std::string &tableName) { return SELECT(conn, tableName); }
INSERT DATABASE::insert(const std::string &tableName) { return INSERT(conn, tableName); }
DELETE DATABASE::remove(const std::string &tableName) { return DELETE(conn, tableName); }
UPDATE DATABASE::update(const std::string &tableName) { return UPDATE(conn, tableName); }
SIZE DATABASE::size(const std::string &tableName) { return SIZE(conn, tableName); }
