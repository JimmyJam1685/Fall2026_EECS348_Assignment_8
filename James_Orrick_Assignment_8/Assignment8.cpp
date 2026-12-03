/*
Program Name: EECS 348 Assignment 8 - MySQL Facade & CSV Loader
Author: James Orrick

Description: Uses a single-method MySQL Facade to create tables, load data from CSV files, and execute Assignment 7 queries.
Inputs: MySQL credentials and CSV files (course.csv, enrollment.csv, faculty.csv, offering.csv, student.csv)
Outputs: Formatted query results from the MySQL database
Collaborators: Gemini, Wyatt Corcoran for source code
Date: 12/3/2026


Compile: g++ Assignment8.cpp -o Assignment8 -lmysqlcppconn
Run: ./Assignment8
*/

// Required C++ header files to access MySQL
#include <mysql_driver.h> // MySQL driver
#include <mysql_connection.h> // MySQL connection
#include <cppconn/statement.h> // MySQL statement
#include <cppconn/resultset.h> // MySQL result set
#include <cppconn/exception.h> // MySQL exception
#include <cppconn/resultset_metadata.h> // MySQL result set metadata

#include <algorithm> // For std::max
#include <cctype> // For std::isspace, std::tolower
#include <cstddef> // For std::size_t
#include <exception> // For std::exception
#include <fstream> // For std::ifstream
#include <iomanip> // For std::setw, std::left
#include <iostream> // For std::cout, std::cerr, std::endl
#include <memory> // For std::unique_ptr
#include <sstream> // For std::ostringstream
#include <stdexcept> // For std::runtime_error
#include <string> // For std::string
#include <vector> // For std::vector

// ============================================================================
// MySQL Facade Class
// Exposes ONLY ONE public method: sqlCommand(std::string)
// ============================================================================
class MySQLFacade {
private:
    std::string host_;
    std::string username_;
    std::string password_;
    std::string schema_;
    std::unique_ptr<sql::Connection> connection_;

    // Establishes the database connection if not already connected
    void ensureConnected() {
        if (!connection_ || connection_->isClosed()) {
            sql::mysql::MySQL_Driver* driver = sql::mysql::get_mysql_driver_instance();
            connection_.reset(driver->connect(host_, username_, password_));
            connection_->setSchema(schema_);
        }
    }

    // Prints a +-----+ border line that matches column widths
    static void printBorder(const std::vector<std::size_t>& widths) {
        std::cout << '+';
        for (std::size_t width : widths) {
            for (std::size_t i = 0; i < width + 2; ++i) {
                std::cout << '-';
            }
            std::cout << '+';
        }
        std::cout << '\n';
    }

    // Prints one formatted table row
    static void printRow(const std::vector<std::string>& row,
                         const std::vector<std::size_t>& widths) {
        std::cout << '|';
        for (std::size_t i = 0; i < row.size(); ++i) {
            std::cout << ' ' << std::left
                      << std::setw(static_cast<int>(widths[i])) << row[i] << " |";
        }
        std::cout << '\n';
    }

    // Prints a ResultSet as a formatted ASCII table
    static void printResultSet(sql::ResultSet& results) {
        sql::ResultSetMetaData* meta = results.getMetaData();
        const unsigned int columns = meta->getColumnCount();

        std::vector<std::string> headers;
        std::vector<std::size_t> widths;
        for (unsigned int c = 1; c <= columns; ++c) {
            headers.push_back(meta->getColumnLabel(c).c_str());
            widths.push_back(headers.back().size());
        }

        std::vector<std::vector<std::string>> rows;
        while (results.next()) {
            std::vector<std::string> row;
            for (unsigned int c = 1; c <= columns; ++c) {
                std::string value = "NULL";
                if (!results.isNull(c)) {
                    value = results.getString(c).c_str();
                }
                widths[c - 1] = std::max(widths[c - 1], value.size());
                row.push_back(value);
            }
            rows.push_back(row);
        }

        printBorder(widths);
        printRow(headers, widths);
        printBorder(widths);
        for (const auto& row : rows) {
            printRow(row, widths);
        }
        printBorder(widths);
        std::cout << "(" << rows.size() << (rows.size() == 1 ? " row)" : " rows)") << '\n';
    }

public:
    MySQLFacade(const std::string& host,
                const std::string& username,
                const std::string& password,
                const std::string& schema)
        : host_(host), username_(username), password_(password), schema_(schema) {}

    // The ONLY method in the Facade: handles connecting and executing any SQL command
    void sqlCommand(std::string command) {
        ensureConnected();
        std::unique_ptr<sql::Statement> statement(connection_->createStatement());
        bool hasResultSet = statement->execute(command);
        if (hasResultSet) {
            std::unique_ptr<sql::ResultSet> results(statement->getResultSet());
            if (results) {
                printResultSet(*results);
            }
        }
    }
};

// ============================================================================
// CSV Parsing & Database Population Helpers
// ============================================================================

// Trims leading/trailing whitespace and carriage returns
std::string trim(const std::string& str) {
    std::size_t start = 0;
    while (start < str.size() && std::isspace(static_cast<unsigned char>(str[start]))) {
        ++start;
    }
    std::size_t end = str.size();
    while (end > start && std::isspace(static_cast<unsigned char>(str[end - 1]))) {
        --end;
    }
    return str.substr(start, end - start);
}

// Parses a single CSV line, respecting double-quoted fields
std::vector<std::string> parseCSVLine(const std::string& line) {
    std::vector<std::string> fields;
    std::string field;
    bool inQuotes = false;

    for (std::size_t i = 0; i < line.size(); ++i) {
        char ch = line[i];
        if (inQuotes) {
            if (ch == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') {
                    field += '"';
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                field += ch;
            }
        } else {
            if (ch == '"') {
                inQuotes = true;
            } else if (ch == ',') {
                fields.push_back(trim(field));
                field.clear();
            } else {
                field += ch;
            }
        }
    }
    fields.push_back(trim(field));
    return fields;
}

// Escapes single quotes for safe SQL string literals
std::string escapeSQL(const std::string& val) {
    std::string escaped;
    escaped.reserve(val.size());
    for (char ch : val) {
        if (ch == '\'') {
            escaped += "''";
        } else if (ch == '\\') {
            escaped += "\\\\";
        } else {
            escaped += ch;
        }
    }
    return escaped;
}

// Case-insensitive string comparison
bool equalsIgnoreCase(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

// Formats a CSV field into a SQL value (NULL, unquoted number, or single-quoted string)
std::string formatSQLValue(const std::string& rawVal, bool isNumeric) {
    if (rawVal.empty() || equalsIgnoreCase(rawVal, "NULL")) {
        return "NULL";
    }
    if (isNumeric) {
        return rawVal;
    }
    return "'" + escapeSQL(rawVal) + "'";
}

// Reads a CSV file and populates the corresponding SQL table using the Facade
void loadTableFromCSV(MySQLFacade& facade,
                      const std::string& filename,
                      const std::string& tableName,
                      const std::vector<std::string>& expectedColumns,
                      const std::vector<bool>& isNumericColumn) {
    std::ifstream file(filename);
    if (!file.is_open()) {
        throw std::runtime_error("Could not open CSV file: " + filename);
    }

    std::string line;
    bool firstRow = true;

    while (std::getline(file, line)) {
        std::string cleaned = trim(line);
        if (cleaned.empty()) {
            continue;
        }

        std::vector<std::string> fields = parseCSVLine(cleaned);

        // Skip header row if the first cell matches the first expected column name
        if (firstRow) {
            firstRow = false;
            if (!fields.empty() && equalsIgnoreCase(fields[0], expectedColumns[0])) {
                continue;
            }
        }

        if (fields.size() < expectedColumns.size()) {
            fields.resize(expectedColumns.size(), "");
        }

        std::ostringstream sql;
        sql << "INSERT INTO " << tableName << " (";
        for (std::size_t i = 0; i < expectedColumns.size(); ++i) {
            if (i > 0) sql << ", ";
            sql << expectedColumns[i];
        }
        sql << ") VALUES (";
        for (std::size_t i = 0; i < expectedColumns.size(); ++i) {
            if (i > 0) sql << ", ";
            sql << formatSQLValue(fields[i], isNumericColumn[i]);
        }
        sql << ");";

        facade.sqlCommand(sql.str());
    }
}

// ============================================================================
// Table Creation & Data Population
// ============================================================================
void createAndPopulateTables(MySQLFacade& facade) {
    // Drop existing tables first to ensure clean runs
    facade.sqlCommand("DROP TABLE IF EXISTS Enrollment;");
    facade.sqlCommand("DROP TABLE IF EXISTS Offering;");
    facade.sqlCommand("DROP TABLE IF EXISTS Course;");
    facade.sqlCommand("DROP TABLE IF EXISTS Faculty;");
    facade.sqlCommand("DROP TABLE IF EXISTS Student;");

    // Create the 5 required tables using the exact specified schemas
    facade.sqlCommand(
        "CREATE TABLE Course (CourseNo CHAR(6), CrsDesc VARCHAR(50), "
        "CrsUnits INTEGER, PRIMARY KEY (CourseNo));"
    );

    facade.sqlCommand(
        "CREATE TABLE Enrollment (OfferNo INTEGER, StdNo CHAR(11), "
        "EnrGrade DECIMAL(3,2), PRIMARY KEY (OfferNo, StdNo));"
    );

    facade.sqlCommand(
        "CREATE TABLE Faculty (FacNo CHAR(11), FacFirstName VARCHAR(30), "
        "FacLastName VARCHAR(30), FacCity VARCHAR(30), FacState CHAR(2), "
        "FacDept CHAR(10), FacRank CHAR(4), FacSalary DECIMAL(10,2), "
        "FacSupervisor CHAR(11), FacHireDate DATE, FacZipCode CHAR(10), "
        "PRIMARY KEY (FacNo));"
    );

    facade.sqlCommand(
        "CREATE TABLE Offering (OfferNo INTEGER, CourseNo CHAR(6), "
        "OffTerm CHAR(6), OffYear INTEGER, OffLocation VARCHAR(30), "
        "OffTime VARCHAR(10), FacNo CHAR(11), OffDays CHAR(6) DEFAULT 'MW', "
        "PRIMARY KEY (OfferNo));"
    );

    facade.sqlCommand(
        "CREATE TABLE Student (StdNo CHAR(11), StdFirstName VARCHAR(50), "
        "StdLastName VARCHAR(50), StdCity VARCHAR(50), StdState CHAR(2), "
        "StdZip CHAR(10), StdMajor CHAR(6), StdClass CHAR(6), "
        "StdGPA DECIMAL(3,2) DEFAULT 0, PRIMARY KEY (StdNo));"
    );

    // Populate tables from corresponding CSV files
    loadTableFromCSV(
        facade, "course.csv", "Course",
        {"CourseNo", "CrsDesc", "CrsUnits"},
        {false, false, true}
    );

    loadTableFromCSV(
        facade, "enrollment.csv", "Enrollment",
        {"OfferNo", "StdNo", "EnrGrade"},
        {true, false, true}
    );

    loadTableFromCSV(
        facade, "faculty.csv", "Faculty",
        {"FacNo", "FacFirstName", "FacLastName", "FacCity", "FacState",
         "FacDept", "FacRank", "FacSalary", "FacSupervisor", "FacHireDate", "FacZipCode"},
        {false, false, false, false, false, false, false, true, false, false, false}
    );

    loadTableFromCSV(
        facade, "offering.csv", "Offering",
        {"OfferNo", "CourseNo", "OffTerm", "OffYear", "OffLocation",
         "OffTime", "FacNo", "OffDays"},
        {true, false, false, true, false, false, false, false}
    );

    loadTableFromCSV(
        facade, "student.csv", "Student",
        {"StdNo", "StdFirstName", "StdLastName", "StdCity", "StdState",
         "StdZip", "StdMajor", "StdClass", "StdGPA"},
        {false, false, false, false, false, false, false, false, true}
    );

    std::cout << "\nCreated and loaded all five tables from CSV files.\n";
}

// ============================================================================
// Assignment 7 Queries (Executed via MySQLFacade::sqlCommand)
// ============================================================================
void printHeading(int number, const std::string& description) {
    std::cout << '\n' << number << ". " << description << '\n';
}

void runAssignment7Queries(MySQLFacade& facade, const std::string& newZip) {
    // Query 1
    printHeading(1,
        "Retrieve all student information for those whose major is 'IS' "
        "from the Student table.");
    facade.sqlCommand(
        "SELECT * FROM Student WHERE StdMajor = 'IS' ORDER BY StdNo;"
    );

    // Query 2
    printHeading(2,
        "Retrieve the student numbers (StdNo) of students who have "
        "enrolled in more than two courses from the Enrollment table.");
    facade.sqlCommand(
        "SELECT StdNo FROM Enrollment GROUP BY StdNo HAVING COUNT(*) > 2 ORDER BY StdNo;"
    );

    // Query 3
    printHeading(3,
        "List the first and last names of all professors from the "
        "Faculty table who have been employed for more than 15 years as "
        "of 2025, including those hired in 2010 or earlier.");
    facade.sqlCommand(
        "SELECT FacFirstName, FacLastName FROM Faculty "
        "WHERE YEAR(FacHireDate) <= 2010 ORDER BY FacLastName, FacFirstName;"
    );

    // Query 4
    printHeading(4,
        "Retrieve all course numbers from the Offering table that were "
        "offered in Summer 2020.");
    facade.sqlCommand(
        "SELECT DISTINCT CourseNo FROM Offering "
        "WHERE OffTerm = 'SUMMER' AND OffYear = 2020 ORDER BY CourseNo;"
    );

    // Query 5
    printHeading(5,
        "List the first and last names of all professors from the "
        "Faculty table who live in Zip code 98114.");
    facade.sqlCommand(
        "SELECT FacFirstName, FacLastName FROM Faculty "
        "WHERE FacZipCode LIKE '98114%' ORDER BY FacLastName, FacFirstName;"
    );

    // Query 6
    printHeading(6,
        "Retrieve the second-highest GPA from the Student table.");
    facade.sqlCommand(
        "SELECT DISTINCT StdGPA AS SecondHighestGPA FROM Student "
        "ORDER BY StdGPA DESC LIMIT 1 OFFSET 1;"
    );

    // Query 7
    printHeading(7,
        "Retrieve the first and last names of individuals who appear in "
        "both the Student and Faculty tables.");
    facade.sqlCommand(
        "SELECT DISTINCT s.StdFirstName AS FirstName, s.StdLastName AS LastName "
        "FROM Student s INNER JOIN Faculty f "
        "ON s.StdFirstName = f.FacFirstName AND s.StdLastName = f.FacLastName "
        "ORDER BY LastName, FirstName;"
    );

    // Query 8
    printHeading(8,
        "Retrieve the student number (StdNo), first and last names, and "
        "the number of selected courses from the Student and Enrollment tables.");
    facade.sqlCommand(
        "SELECT s.StdNo, s.StdFirstName, s.StdLastName, COUNT(e.OfferNo) AS CourseCount "
        "FROM Student s LEFT JOIN Enrollment e ON s.StdNo = e.StdNo "
        "GROUP BY s.StdNo, s.StdFirstName, s.StdLastName ORDER BY s.StdNo;"
    );

    // Query 9
    printHeading(9,
        "Retrieve the first and last names of professors, along with "
        "their salaries, for the top three highest-paid professors from "
        "the Faculty table.");
    facade.sqlCommand(
        "SELECT FacFirstName, FacLastName, FacSalary FROM Faculty "
        "ORDER BY FacSalary DESC, FacLastName, FacFirstName LIMIT 3;"
    );

    // Query 10
    printHeading(10,
        "Insert a junior CS student named ALICE SMITH from TOPEKA, KS, "
        "Zip 66610-1234, with student number 888-88-8888 and a GPA of "
        "3.85 into the Student table. Then display the updated table "
        "using SELECT * FROM Student.");
    facade.sqlCommand(
        "INSERT INTO Student (StdNo, StdFirstName, StdLastName, StdCity, "
        "StdState, StdZip, StdMajor, StdClass, StdGPA) "
        "VALUES ('888-88-8888', 'ALICE', 'SMITH', 'TOPEKA', "
        "'KS', '66610-1234', 'CS', 'JR', 3.85);"
    );
    facade.sqlCommand("SELECT * FROM Student ORDER BY StdNo;");

    // Query 11
    printHeading(11,
        "Retrieve all student information from the Student table for "
        "students who do not have any enrollment records in the "
        "Enrollment table.");
    facade.sqlCommand(
        "SELECT * FROM Student s WHERE NOT EXISTS ("
        "SELECT 1 FROM Enrollment e WHERE e.StdNo = s.StdNo) ORDER BY s.StdNo;"
    );

    // Query 12
    printHeading(12,
        "Student BOB NORBERT has moved to Overland Park, Kansas (KS). "
        "Update the StdCity and StdZip fields in the Student table to "
        "reflect this change, and then display the updated table using "
        "SELECT * FROM Student.");
    facade.sqlCommand(
        "UPDATE Student SET StdCity = 'OVERLAND PARK', StdState = 'KS', "
        "StdZip = '" + escapeSQL(newZip) + "' "
        "WHERE StdFirstName = 'BOB' AND StdLastName = 'NORBERT';"
    );
    facade.sqlCommand("SELECT * FROM Student ORDER BY StdNo;");
}

// ============================================================================
// Main Function
// ============================================================================
std::string prompt(const std::string& message) {
    std::cout << message << std::flush;
    std::string value;
    if (!std::getline(std::cin, value)) {
        throw std::runtime_error("Input ended unexpectedly.");
    }
    return value;
}

int main() {
    try {
        const std::string host = "tcp://mysql.eecs.ku.edu:3306";
        const std::string username = prompt("MySQL username: ");
        const std::string password = prompt("MySQL password (visible): ");
        const std::string newZip = "66204-1234";

        // Instantiate the MySQL Facade (schema matches username on EECS server)
        MySQLFacade dbFacade(host, username, password, username);

        // Create tables and load rows from CSV files via the Facade
        createAndPopulateTables(dbFacade);

        // Execute all 12 Assignment 7 queries via the Facade
        runAssignment7Queries(dbFacade, newZip);

    } catch (const sql::SQLException& error) {
        std::cerr << "\nMySQL error: " << error.what()
                  << " (error code " << error.getErrorCode()
                  << ", SQLState " << error.getSQLState() << ")\n";
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "\nError: " << error.what() << '\n';
        return 1;
    }
    return 0;
}