import React from 'react';
import {AppRegistry, Platform, TurboModuleRegistry} from 'react-native';
import {createNativeController} from '@mostorm/axiom-react-native';
import {AxiomDemo} from '@mostorm/axiom-react-native/demo';
import {makeRunner} from './runner';

const bridge = TurboModuleRegistry.getEnforcing('SoakEvidence');
const app = makeRunner(AxiomDemo, createNativeController, Platform.OS, bridge);
AppRegistry.registerComponent('AxiomSdkConsumer', () => app);
