module github.com/gilbert-1705/pcl-buddycamlocal/extension/tools/manifest-check

go 1.26.12

require (
	github.com/prusa3d/prusa-connect/sdk v0.0.0
	gopkg.in/yaml.v3 v3.0.1
)

replace github.com/prusa3d/prusa-connect/sdk => ../../.core/sdk
