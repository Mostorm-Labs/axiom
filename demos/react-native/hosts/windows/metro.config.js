const {getDefaultConfig, mergeConfig} = require('@react-native/metro-config');
module.exports = mergeConfig(getDefaultConfig(__dirname), {
  resolver: {
    blockList: [/[/\\]windows[/\\](x64|ARM64|packages)[/\\]/, /.*\.ProjectImports\.zip$/],
  },
});
