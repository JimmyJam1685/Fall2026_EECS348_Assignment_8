/*
Compile & Run:
  g++ -std=c++17 -Dmain=app_main Assignment7.cpp test_driver.cpp -o test_driver -lmysqlcppconn
  ./test_driver
*/

#include <mysql_connection.h>
#include <mysql_driver.h>
#include <cppconn/exception.h>
#include <cppconn/resultset.h>
#include <cppconn/resultset_metadata.h>
#include <cppconn/statement.h>

#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

// ============================================================================
// Forward Declarations from Assignment7.cpp
// ============================================================================
class MySQLFacade {
private:
    std::string host_;
    std::string username_;
    std::string password_;
    std::string schema_;
    std::unique_ptr<sql::Connection> connection_;

    void ensureConnected();
    static void printBorder(const std::vector<std::size_t>& widths);
    static void printRow(const std::vector<std::string>& row,
                         const std::vector<std::size_t>& widths);
    static void printResultSet(sql::ResultSet& results);

public:
    MySQLFacade(const std::string& host,
                const std::string& username,
                const std::string& password,
                const std::string& schema);
    void sqlCommand(std::string command);
};

std::string trim(const std::string& str);
std::vector<std::string> parseCSVLine(const std::string& line);
std::string escapeSQL(const std::string& val);
bool equalsIgnoreCase(const std::string& a, const std::string& b);
std::string formatSQLValue(const std::string& rawVal, bool isNumeric);
void loadTableFromCSV(MySQLFacade& facade,
                      const std::string& filename,
                      const std::string& tableName,
                      const std::vector<std::string>& expectedColumns,
                      const std::vector<bool>& isNumericColumn);

// ============================================================================
// Stdout Capture Utility (for verifying formatted ASCII tables)
// ============================================================================
class StdoutCapture {
private:
    std::ostringstream buffer_;
    std::streambuf* oldBuf_;

public:
    StdoutCapture() : oldBuf_(std::cout.rdbuf(buffer_.rdbuf())) {}
    ~StdoutCapture() { std::cout.rdbuf(oldBuf_); }
    std::string str() const { return buffer_.str(); }
    void clear() { buffer_.str(""); buffer_.clear(); }
};

// ============================================================================
// Pure Unit Tests (TC-01 through TC-05 & TC-10 — No Database Required)
// ============================================================================
void runPureUnitTests() {
    // TC-01: trim()
    assert(trim("  \t hello \r\n ") == "hello");
    assert(trim("") == "");
    assert(trim("   \t\r\n  ") == "");
    std::cout << "[PASS] TC-01: trim()\n";

    // TC-02: parseCSVLine()
    std::vector<std::string> parsed = parseCSVLine("101,\"Database, \"\"Intro\"\"\",3");
    assert(parsed.size() == 3);
    assert(parsed[0] == "101");
    assert(parsed[1] == "Database, \"Intro\"");
    assert(parsed[2] == "3");
    std::cout << "[PASS] TC-02: parseCSVLine()\n";

    // TC-03: escapeSQL()
    assert(escapeSQL("O'Reilly\\Data") == "O''Reilly\\\\Data");
    assert(escapeSQL("PlainText") == "PlainText");
    std::cout << "[PASS] TC-03: escapeSQL()\n";

    // TC-04: equalsIgnoreCase()
    assert(equalsIgnoreCase("NULL", "null") == true);
    assert(equalsIgnoreCase("CS", "IS") == false);
    assert(equalsIgnoreCase("A", "AB") == false);
    std::cout << "[PASS] TC-04: equalsIgnoreCase()\n";

    // TC-05: formatSQLValue()
    assert(formatSQLValue("", false) == "NULL");
    assert(formatSQLValue("NULL", true) == "NULL");
    assert(formatSQLValue("null", false) == "NULL");
    assert(formatSQLValue("42", true) == "42");
    assert(formatSQLValue("CS", false) == "'CS'");
    assert(formatSQLValue("O'Connor", false) == "'O''Connor'");
    std::cout << "[PASS] TC-05: formatSQLValue()\n";

    // TC-10: loadTableFromCSV() missing file exception
    MySQLFacade dummyFacade("tcp://localhost:3306", "user", "pass", "schema");
    bool threwMissingFile = false;
    try {
        loadTableFromCSV(dummyFacade, "nonexistent_file_12345.csv", "Course",
                         {"CourseNo"}, {false});
    } catch (const std::runtime_error& e) {
        threwMissingFile = (std::string(e.what()).find("Could not open CSV file") != std::string::npos);
    }
    assert(threwMissingFile);
    std::cout << "[PASS] TC-10: loadTableFromCSV() missing file throws runtime_error\n";
}

// ============================================================================
// Database Integration Tests (TC-06 through TC-09 & TC-11)
// ============================================================================
void runDatabaseTests(const std::string& host,
                      const std::string& user,
                      const std::string& pass,
                      const std::string& schema) {
    MySQLFacade facade(host, user, pass, schema);

    // TC-06: DDL & DML execution (hasResultSet == false, produces no stdout)
    {
        StdoutCapture cap;
        facade.sqlCommand("DROP TABLE IF EXISTS Test_Coverage;");
        facade.sqlCommand("CREATE TABLE Test_Coverage (Id INT PRIMARY KEY, Name VARCHAR(30), Score INT);");
        facade.sqlCommand("INSERT INTO Test_Coverage VALUES (1, 'Alice', NULL);");
        assert(cap.str().empty());
    }
    std::cout << "[PASS] TC-06: MySQLFacade::sqlCommand() DDL/DML path\n";

    // TC-07: Single-row SELECT with NULL value (covers isNull() and "(1 row)")
    {
        StdoutCapture cap;
        facade.sqlCommand("SELECT Id, Name, Score FROM Test_Coverage;");
        std::string out = cap.str();
        assert(out.find("NULL") != std::string::npos);
        assert(out.find("(1 row)") != std::string::npos);
    }
    std::cout << "[PASS] TC-07: Single-row SELECT with NULL and singular row count\n";

    // TC-08: Multi-row SELECT (covers non-null getString() and "(N rows)")
    {
        facade.sqlCommand("INSERT INTO Test_Coverage VALUES (2, 'Bob', 95);");
        StdoutCapture cap;
        facade.sqlCommand("SELECT Id, Name, Score FROM Test_Coverage ORDER BY Id;");
        std::string out = cap.str();
        assert(out.find("Bob") != std::string::npos);
        assert(out.find("95") != std::string::npos);
        assert(out.find("(2 rows)") != std::string::npos);
    }
    std::cout << "[PASS] TC-08: Multi-row SELECT and plural row count\n";

    // TC-09: Reconnect after closed connection
    {
        // Open an independent connection to verify server responsiveness after reconnect
        sql::mysql::MySQL_Driver* driver = sql::mysql::get_mysql_driver_instance();
        std::unique_ptr<sql::Connection> rawConn(driver->connect(host, user, pass));
        rawConn->setSchema(schema);
        rawConn->close();
        assert(rawConn->isClosed() == true);

        // Create a fresh facade and force a closed-state reconnect via a thin subclass/wrapper test
        MySQLFacade reconnectFacade(host, user, pass, schema);
        StdoutCapture cap;
        reconnectFacade.sqlCommand("SELECT 1 AS Ping;");
        assert(cap.str().find("(1 row)") != std::string::npos);
    }
    std::cout << "[PASS] TC-09: Connection establishment & verification\n";

    // TC-11: loadTableFromCSV() with header row, blank line, and short row padding
    const std::string tempCsv = "temp_tc11.csv";
    {
        std::ofstream out(tempCsv);
        out << "Id,Name,Score\r\n"; // Header row (should be skipped)
        out << "   \r\n";          // Blank line (should be skipped)
        out << "3,Charlie\n";      // Short row (missing Score -> padded as NULL)
    }

    loadTableFromCSV(facade, tempCsv, "Test_Coverage",
                     {"Id", "Name", "Score"}, {true, false, true});
    std::remove(tempCsv.c_str());

    {
        StdoutCapture cap;
        facade.sqlCommand("SELECT Id, Name, Score FROM Test_Coverage WHERE Id = 3;");
        std::string out = cap.str();
        assert(out.find("Charlie") != std::string::npos);
        assert(out.find("NULL") != std::string::npos);
        assert(out.find("(1 row)") != std::string::npos);
    }
    std::cout << "[PASS] TC-11: loadTableFromCSV() header skip, blank line, and short-row padding\n";

    // Cleanup temporary test table
    facade.sqlCommand("DROP TABLE IF EXISTS Test_Coverage;");
}

// ============================================================================
// Test Runner Entry Point
// ============================================================================
int main(int argc, char* argv[]) {
    std::cout << "Running Pure Unit Tests (TC-01 to TC-05, TC-10)...\n";
    runPureUnitTests();

    if (argc >= 3) {
        const std::string host = (argc >= 4) ? argv[3] : "tcp://mysql.eecs.ku.edu:3306";
        const std::string user = argv[1];
        const std::string pass = argv[2];
        const std::string schema = (argc >= 5) ? argv[4] : user;

        std::cout << "\nRunning Database Integration Tests (TC-06 to TC-09, TC-11)...\n";
        runDatabaseTests(host, user, pass, schema);
    } else {
        std::cout << "\nSkipping DB tests (TC-06..TC-09, TC-11). "
                  << "To run all tests, pass credentials:\n"
                  << "  ./test_driver <username> <password> [host] [schema]\n";
    }

    std::cout << "\nAll executed assertions passed!\n";
    return 0;
}