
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

#pragma once

#include <sqlite3/sqlite3.h>
#include <string>
#include <vector>
#include <functional>
#include <unordered_map>
#include "Table.hpp"
#include "Select.hpp"
#include "Insert.hpp"
#include "Delete.hpp"
#include "Update.hpp"
#include "Size.hpp"

class DATABASE
{
private:
    sqlite3 *conn;

public:
    DATABASE(const std::string &filePath);
    ~DATABASE();

    [[nodiscard]] std::vector<std::unordered_map<std::string, std::string>> query(const std::string &sql) const;
    void exec(const std::string &sql) const;

    // 底层连接：需要按列序取值的调用方（Anki 同步、撤销恢复）直接用，
    // 上面的 query() 返回 unordered_map，列序会丢。
    sqlite3 *handle() const { return conn; }
    // 连接是否可用（构造函数不会抛异常，调用方需自检）
    bool ok() const { return conn != nullptr; }

    TABLE table(const std::string &tableName);
    SELECT select(const std::string &tableName);
    INSERT insert(const std::string &tableName);
    DELETE remove(const std::string &tableName);
    UPDATE update(const std::string &tableName);
    SIZE size(const std::string &tableName);
};
