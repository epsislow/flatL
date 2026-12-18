-- Bundled MariaDB Connector/C in FlatL dbmar does not ship caching_sha2_password plugin .so.
-- Use mysql_native_password for the fixture user so MySQL 8 accepts the vendored client.
ALTER USER 'flatl'@'%' IDENTIFIED WITH mysql_native_password BY 'flatl';
FLUSH PRIVILEGES;